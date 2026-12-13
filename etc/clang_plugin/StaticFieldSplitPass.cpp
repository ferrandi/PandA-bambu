/*
 *
 *        _/_/_/    _/_/   _/    _/ _/_/_/    _/_/
 *       _/   _/ _/    _/ _/_/  _/ _/   _/ _/    _/
 *      _/_/_/  _/_/_/_/ _/  _/_/ _/   _/ _/_/_/_/
 *     _/      _/    _/ _/    _/ _/   _/ _/    _/
 *    _/      _/    _/ _/    _/ _/_/_/  _/    _/
 *
 *  ***********************************************
 *                   PandA Project
 *   URL: https://github.com/ferrandi/PandA-bambu
 *            Politecnico di Milano - DEIB
 *             System Architectures Group
 *  ***********************************************
 *   Copyright (C) 2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file StaticFieldSplitPass.cpp
 * @brief Split of the internal aggregates of structs into one object per field.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#include "StaticFieldSplitPass.hpp"

#if LLVM_VERSION_MAJOR >= 13
#include "TransformRemarks.hpp"

#include "llvm/ADT/APInt.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DataLayout.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Operator.h"
#include "llvm/Support/Alignment.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/KnownBits.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace llvm;

static cl::opt<bool> StaticFieldSplit("panda-static-field-split", cl::init(true),
                                      cl::desc("Split the internal globals of structs into one global per field "
                                               "(StaticFieldSplitPass)"));
static cl::opt<bool> StaticFieldSplitReport("panda-static-field-split-report", cl::init(false),
                                            cl::desc("Report the globals split by StaticFieldSplitPass"));
static cl::opt<unsigned> StaticFieldSplitMaxScalars(
    "panda-static-field-split-max-scalars", cl::init(64),
    cl::desc("Largest number of elements of a scalar field accessed only with constant indices that "
             "StaticFieldSplitPass splits into one global per element"));
static cl::opt<bool> StaticFieldSplitIRBounds(
    "panda-static-field-split-ir-bounds", cl::init(false),
    cl::desc("Do not assume that a variable index stays in its array, as the source language requires and LLVM IR "
             "does not: split only when the index is known to stay in it (bambu sets it for .ll and .bc inputs)"));

namespace
{
   /// One step from an aggregate into one of its elements. The index of an array step is the sum of its addends: a
   /// GEP whose first index moves a pointer to an array element adds that index to the one that reached the element.
   struct Step
   {
      Type* container;
      SmallVector<Value*, 2> addends;
      /// The position was reached through a positive byte offset: its address is also one past the end of the element
      /// before it, maybe in another field, so moving back from it may leave the object it names.
      bool boundary = false;

      bool isStruct() const
      {
         return container->isStructTy();
      }

      unsigned field() const
      {
         return static_cast<unsigned>(cast<ConstantInt>(addends.front())->getZExtValue());
      }

      Type* element() const
      {
         return isStruct() ? cast<StructType>(container)->getElementType(field()) :
                             cast<ArrayType>(container)->getElementType();
      }

      /// The index when it is a constant, -1 otherwise.
      int64_t constantIndex() const
      {
         int64_t sum = 0;
         for(const auto addend : addends)
         {
            const auto C = dyn_cast<ConstantInt>(addend);
            if(!C)
            {
               return -1;
            }
            sum += C->getSExtValue();
         }
         return sum;
      }

      /// False when the index of an array step is a constant outside the array: the access would reach another
      /// element or field of the global, which the split would move.
      bool inRange() const
      {
         if(isStruct())
         {
            return true;
         }
         int64_t sum = 0;
         for(const auto addend : addends)
         {
            const auto C = dyn_cast<ConstantInt>(addend);
            if(!C)
            {
               return true;
            }
            sum += C->getSExtValue();
         }
         return sum >= 0 && static_cast<uint64_t>(sum) < cast<ArrayType>(container)->getNumElements();
      }
   };
   using Position = SmallVector<Step, 8>;
   /// The fields chosen along the first steps of a position: the field of a struct step, -1 for an array step.
   using Slot = std::vector<int>;

   Type* typeAt(Type* root, const Position& P, size_t n)
   {
      return n == 0 ? root : P[n - 1].element();
   }

   Slot slotOf(const Position& P, size_t n)
   {
      Slot slot;
      for(size_t i = 0; i < n; ++i)
      {
         slot.push_back(P[i].isStruct() ? static_cast<int>(P[i].field()) : -1);
      }
      return slot;
   }

   /// True when T holds a union, whose members overlap: the LLVM type of a union is only one of them, so the layout
   /// the pass sees is not the only way the object is accessed (union { struct { int a[2]; int n; } s; int w[3]; }:
   /// u.w[2] is u.s.n). Clang names union types union.*, and gives a literal struct type to a global whose union is
   /// initialized through another member than the one its type holds: both are left alone.
   bool containsUnion(Type* T)
   {
      if(const auto ST = dyn_cast<StructType>(T))
      {
         if(ST->isLiteral() || (ST->hasName() && ST->getName().substr(0, 6) == "union."))
         {
            return true;
         }
         return std::any_of(ST->element_begin(), ST->element_end(), [](Type* E) { return containsUnion(E); });
      }
      if(const auto AT = dyn_cast<ArrayType>(T))
      {
         return containsUnion(AT->getElementType());
      }
      return false;
   }

   /// True when T holds a type clang names union.*, for the remarks.
   bool containsNamedUnion(Type* T)
   {
      if(const auto ST = dyn_cast<StructType>(T))
      {
         return (ST->hasName() && ST->getName().substr(0, 6) == "union.") ||
                std::any_of(ST->element_begin(), ST->element_end(), [](Type* E) { return containsNamedUnion(E); });
      }
      if(const auto AT = dyn_cast<ArrayType>(T))
      {
         return containsNamedUnion(AT->getElementType());
      }
      return false;
   }

   bool containsStruct(Type* T);

   /// Why containsUnion holds for T, for the remarks: a union, or a literal struct type, which clang gives to an
   /// initialized union and to an aggregate initialized in parts; empty for a literal struct of arrays and scalars
   /// only, an array whose initializer ends in zeros (static const char t[64] = {8, 7}), which has no field to split.
   std::string unionReason(Type* T, const char* what)
   {
      if(containsNamedUnion(T))
      {
         return std::string(what) + " a union, whose members overlap: the same bytes may be reached as another member, "
                                    "which a split by field would separate";
      }
      const auto ST = dyn_cast<StructType>(T);
      if(ST && ST->isLiteral() &&
         std::none_of(ST->element_begin(), ST->element_end(), [](Type* E) { return containsStruct(E); }))
      {
         return "";
      }
      return std::string(what) + " a literal struct type, as clang gives to an initialized union or to an aggregate "
                                 "initialized in parts: the type does not tell the fields of the source apart";
   }

   bool containsStruct(Type* T)
   {
      if(T->isStructTy())
      {
         return true;
      }
      if(const auto AT = dyn_cast<ArrayType>(T))
      {
         return containsStruct(AT->getElementType());
      }
      return false;
   }

   /// True for a typed pointer (clang up to 15, and clang 16 as bambu runs it, with -no-opaque-pointers).
   bool isTypedPointer(Type* T)
   {
#if LLVM_VERSION_MAJOR >= 17
      (void)T;
      return false;
#elif LLVM_VERSION_MAJOR >= 14
      return !T->isOpaquePointerTy();
#else
      (void)T;
      return true;
#endif
   }

   /// The pointee of a typed pointer, null for an opaque pointer.
   Type* pointeeType(Type* T)
   {
#if LLVM_VERSION_MAJOR >= 17
      (void)T;
      return nullptr;
#else
      const auto PT = dyn_cast<PointerType>(T);
      if(!PT || PT->isOpaque())
      {
         return nullptr;
      }
#if LLVM_VERSION_MAJOR >= 15
      return PT->getNonOpaquePointerElementType();
#else
      return PT->getElementType();
#endif
#endif
   }

   struct Access
   {
      Instruction* I;
      Position position;
      bool inbounds;
      /// The steps of the position up to the object the access ends in, after the split.
      size_t depth = 0;
   };

   /// The uses of one global, mapped onto positions of its type.
   class GlobalUses
   {
      const DataLayout& DL;
      Type* root;
      IntegerType* index_type;

    public:
      std::vector<Access> accesses;
      /// Positions read or written as a whole: nothing inside them is split.
      std::set<Slot> whole;
      /// The GEP and cast instructions derived from the global, parents first.
      std::vector<Instruction*> chain;
      /// Why a use cannot be mapped, for the remarks: the first reason, and the user it is about.
      std::string why;
      const User* why_user = nullptr;

      bool fail(const Twine& reason, const User* user)
      {
         if(why.empty())
         {
            why = reason.str();
            why_user = user;
         }
         return false;
      }

      GlobalUses(const DataLayout& _DL, Type* _root, IntegerType* _index_type)
          : DL(_DL), root(_root), index_type(_index_type)
      {
      }

      Type* rootType() const
      {
         return root;
      }

      IntegerType* indexType() const
      {
         return index_type;
      }

      /// Moves P down through zero-offset elements until it reaches an object of type target.
      bool descendTo(Position& P, Type* target) const
      {
         for(;;)
         {
            const auto cur = typeAt(root, P, P.size());
            if(cur == target)
            {
               return true;
            }
            const auto boundary = !P.empty() && P.back().boundary;
            if(const auto ST = dyn_cast<StructType>(cur))
            {
               if(ST->isOpaque() || ST->getNumElements() == 0)
               {
                  return false;
               }
               P.push_back(Step{ST, {ConstantInt::get(Type::getInt32Ty(ST->getContext()), 0)}, boundary});
            }
            else if(const auto AT = dyn_cast<ArrayType>(cur))
            {
               if(AT->getNumElements() == 0)
               {
                  return false;
               }
               P.push_back(Step{AT, {ConstantInt::get(index_type, 0)}, boundary});
            }
            else
            {
               return false;
            }
         }
      }

      /// Moves P down by a constant number of bytes, which must stay inside the object P is at.
      bool descendByOffset(Position& P, uint64_t offset) const
      {
         const auto moved = offset != 0;
         while(offset)
         {
            const auto cur = typeAt(root, P, P.size());
            if(const auto ST = dyn_cast<StructType>(cur))
            {
               if(ST->isOpaque())
               {
                  return false;
               }
               const auto SL = DL.getStructLayout(ST);
               if(offset >= static_cast<uint64_t>(SL->getSizeInBytes()))
               {
                  return false;
               }
               const auto field = SL->getElementContainingOffset(offset);
               offset -= static_cast<uint64_t>(SL->getElementOffset(field));
               P.push_back(Step{ST, {ConstantInt::get(Type::getInt32Ty(ST->getContext()), field)}});
            }
            else if(const auto AT = dyn_cast<ArrayType>(cur))
            {
               const auto size = static_cast<uint64_t>(DL.getTypeAllocSize(AT->getElementType()));
               if(size == 0 || offset / size >= AT->getNumElements())
               {
                  return false;
               }
               P.push_back(Step{AT, {ConstantInt::get(index_type, offset / size)}});
               offset %= size;
            }
            else
            {
               return false;
            }
         }
         if(moved)
         {
            P.back().boundary = true;
         }
         return true;
      }

      /// True when the index is known not to be negative, as the GEP uses it: at the width of index_type, to which
      /// the GEP truncates a wider index (an i64 index known not to be negative may be negative in 32 bits).
      bool nonNegative(const Value* index) const
      {
         if(index->getType()->getScalarSizeInBits() > index_type->getBitWidth())
         {
            const auto known = computeKnownBits(index, DL);
            return known.Zero[index_type->getBitWidth() - 1];
         }
#if LLVM_VERSION_MAJOR >= 18
         return isKnownNonNegative(index, SimplifyQuery(DL));
#else
         return isKnownNonNegative(index, DL);
#endif
      }

      /// True when the index of the array step is known to stay below the number of elements of the array: every
      /// addend is a constant or has known bits that bound it, at the width the GEP uses it, and their sum is in range.
      bool boundedIndex(const Step& step) const
      {
         const auto bits = index_type->getBitWidth();
         uint64_t max = 0;
         for(const auto addend : step.addends)
         {
            uint64_t addend_max = 0;
            if(const auto C = dyn_cast<ConstantInt>(addend))
            {
               if(C->isNegative())
               {
                  return false;
               }
               addend_max = C->getZExtValue();
            }
            else
            {
               auto known = computeKnownBits(addend, DL);
               if(known.getBitWidth() > bits)
               {
                  known = known.trunc(bits);
               }
               // A narrower index is sign extended: it must not be negative at its own width either.
               if(!known.isNonNegative())
               {
                  return false;
               }
               const auto known_max = known.getMaxValue();
               if(known_max.getActiveBits() > 32)
               {
                  return false;
               }
               addend_max = known_max.getZExtValue();
            }
            max += addend_max;
         }
         return max < cast<ArrayType>(step.container)->getNumElements();
      }

      /// In LLVM IR a GEP only has to stay in the global, so a variable index may leave the array it indexes for
      /// whatever is around it. Unless the source language rules that out (StaticFieldSplitIRBounds off, the input is
      /// C or C++), the index of an array that is not the whole global must be known to stay in it. So must the index
      /// of the whole global when the GEP is not inbounds: its offset wraps around the address space, and the split
      /// changes the stride (2^29 elements of 8 bytes wrap to offset 0 on 32 bits, of 4 bytes they do not).
      bool indexMayLeaveArray(const Position& Q, bool inbounds) const
      {
         const auto& step = Q.back();
         return StaticFieldSplitIRBounds && !step.isStruct() && step.constantIndex() < 0 &&
                (Q.size() > 1 || !inbounds) && !boundedIndex(step);
      }

      /// A variable index of an array of bytes, with typed pointers: C and C++ let a pointer to a character type walk
      /// the bytes of the whole object, and LLVM folds ((unsigned char *)&g)[i], or ((unsigned char *)&g + 4)[i], into
      /// the GEP of the array of bytes at that offset, as if it were g.a[i] or g.b[i]. Unless the array is the whole
      /// global or the index is known to stay in it, the walk may reach the other fields.
      bool byteWalkMayLeaveArray(const Position& Q, bool typed) const
      {
         const auto& step = Q.back();
         return typed && !step.isStruct() && step.constantIndex() < 0 &&
                static_cast<uint64_t>(DL.getTypeAllocSize(step.element())) == 1 &&
                static_cast<uint64_t>(DL.getTypeAllocSize(step.container)) <
                    static_cast<uint64_t>(DL.getTypeAllocSize(root)) &&
                !boundedIndex(step);
      }

      /// True when an element of type T can end right before the array that the last step of Q enters: T is the type of
      /// the object before it, or of the last element or field of that object, and so on down. LLVM folds pointer
      /// arithmetic across such a boundary into an index of the later array: the constant folder turns s.a + 4, one
      /// past the end of s.a, into &s.b[0], and (s.a + 4)[-k], which reads s.a[4 - k], becomes s.b[-k].
      bool precededByElementOfType(const Position& Q, Type* T) const
      {
         const auto endsWith = [&](Type* X) {
            for(;;)
            {
               if(X == T)
               {
                  return true;
               }
               if(const auto AT = dyn_cast<ArrayType>(X); AT && AT->getNumElements() != 0)
               {
                  X = AT->getElementType();
               }
               else if(const auto ST = dyn_cast<StructType>(X); ST && !ST->isOpaque() && ST->getNumElements() != 0)
               {
                  X = ST->getElementType(ST->getNumElements() - 1);
               }
               else
               {
                  return false;
               }
            }
         };
         for(size_t k = Q.size() - 1; k-- > 0;)
         {
            const auto& step = Q[k];
            if(step.isStruct())
            {
               if(step.field() != 0)
               {
                  return endsWith(cast<StructType>(step.container)->getElementType(step.field() - 1));
               }
               continue;
            }
            // An element before the current one of the array; a variable index may also be 0, so the search goes on.
            const auto index = step.constantIndex();
            if(index > 0)
            {
               return endsWith(step.element());
            }
            if(index < 0 && endsWith(step.element()))
            {
               return true;
            }
         }
         // The array starts the global: a negative index would leave the object.
         return false;
      }

      /// An index of the array entered by the last step of Q, which a folded pointer arithmetic may have made
      /// negative to reach an earlier field: it must be known not to be negative.
      bool indexStaysInArray(const Position& Q) const
      {
         const auto& step = Q.back();
         if(step.constantIndex() >= 0 || !precededByElementOfType(Q, step.element()))
         {
            return true;
         }
         for(const auto addend : step.addends)
         {
            const auto C = dyn_cast<ConstantInt>(addend);
            if(C ? C->isNegative() : !nonNegative(addend))
            {
               return false;
            }
         }
         return true;
      }

      /// Moves P to the position the GEP computes from it. A constant offset is mapped through the layout, from the
      /// object at P: the i8 GEPs of LLVM 19 are byte offsets, whatever object their source type happens to match. A
      /// GEP with variable indices is followed through its typed indices from the object of its source type; its
      /// first index may move the pointer over the elements of the array that holds that object, within the array.
      bool applyGEP(const GEPOperator& GEP, Position& P, std::string& reason) const
      {
         static const char* byte_walk =
             "a variable index walks an array of bytes that is not the whole object, and a pointer to bytes may walk "
             "all the bytes of the object, the other fields included; bound the index (a mask or a comparison)";
         // The index of a field array, or the index of the whole global in a GEP that is not inbounds.
         const auto leaves = [](const Position& Q) -> const char* {
            return Q.size() > 1 ?
                       "an index of an array field is not known to stay in that array: LLVM IR, unlike C and C++, "
                       "allows it to reach the other fields; bound the index (a mask or a comparison) or compile the "
                       "C/C++ source" :
                       "an index of the object, in an address computation that is not inbounds, is not known to stay "
                       "in it: its offset may wrap around the address space, differently once the object is split; "
                       "bound the index (a mask or a comparison) or compile the C/C++ source";
         };
         static const char* back_to_field = "a variable index of an array field may be negative and reach back "
                                            "into an earlier field (pointer arithmetic from the end of a field)";
         if(GEP.getNumIndices() == 0)
         {
            return true;
         }
         const auto SE = GEP.getSourceElementType();
         const auto typed = isTypedPointer(GEP.getPointerOperandType());
         // An access through a union type: the object is also seen as another member, which the split ignores.
         if(containsUnion(SE))
         {
            reason = unionReason(SE, "it is accessed through");
            if(reason.empty())
            {
               reason = "it is accessed through a literal struct type, which does not tell its fields apart";
            }
            return false;
         }
         APInt offset(DL.getIndexTypeSizeInBits(GEP.getType()), 0);
         const auto constant = GEP.accumulateConstantOffset(DL, offset);
         if(constant && !offset.isNegative())
         {
            Position Q = P;
            if(descendByOffset(Q, offset.getZExtValue()))
            {
               P = Q;
               return true;
            }
         }
         Position Q = P;
         if(!descendTo(Q, SE))
         {
            reason = "an address computation over an object of another type: its fields cannot be told apart";
            return false;
         }
         auto it = GEP.idx_begin();
         if(const auto first = dyn_cast<ConstantInt>(*it); !first || !first->isZero())
         {
            // Pointer arithmetic over the elements of the array that holds the object. A variable byte offset is
            // generic address arithmetic, not an index into an array of bytes. From a position reached through a
            // byte offset, a step back may be meant for the element before it (one past the end of s.a is the start
            // of s.b): only an index known not to be negative is unambiguous there.
            if(Q.empty() || Q.back().isStruct() || Q.back().element() != SE)
            {
               reason = Q.empty() ? "pointer arithmetic moves its address beyond the whole object" :
                                    "pointer arithmetic moves a pointer to a field beyond that field";
               return false;
            }
            if(!first && SE->isIntegerTy(8))
            {
               reason = "a variable byte offset is added to its address";
               return false;
            }
            if(Q.back().boundary && !nonNegative(*it))
            {
               reason = back_to_field;
               return false;
            }
            Q.back().addends.push_back(*it);
            if(!Q.back().inRange())
            {
               reason = "a constant index is outside its array";
               return false;
            }
            if(!indexStaysInArray(Q))
            {
               reason = back_to_field;
               return false;
            }
            if(indexMayLeaveArray(Q, GEP.isInBounds()))
            {
               reason = leaves(Q);
               return false;
            }
            if(byteWalkMayLeaveArray(Q, typed))
            {
               reason = byte_walk;
               return false;
            }
         }
         auto cur = SE;
         for(++it; it != GEP.idx_end(); ++it)
         {
            if(const auto ST = dyn_cast<StructType>(cur))
            {
               const auto CI = dyn_cast<ConstantInt>(*it);
               if(!CI)
               {
                  reason = "a field is selected at run time";
                  return false;
               }
               Q.push_back(Step{ST, {CI}, !Q.empty() && Q.back().boundary && CI->isZero()});
               cur = ST->getElementType(static_cast<unsigned>(CI->getZExtValue()));
            }
            else if(const auto AT = dyn_cast<ArrayType>(cur); AT && AT->getNumElements() != 0)
            {
               const auto zero = isa<ConstantInt>(*it) && cast<ConstantInt>(*it)->isZero();
               Q.push_back(Step{AT, {*it}, !Q.empty() && Q.back().boundary && zero});
               if(!Q.back().inRange())
               {
                  reason = "a constant index is outside its array";
                  return false;
               }
               if(!indexStaysInArray(Q))
               {
                  reason = back_to_field;
                  return false;
               }
               if(indexMayLeaveArray(Q, GEP.isInBounds()))
               {
                  reason = leaves(Q);
                  return false;
               }
               if(byteWalkMayLeaveArray(Q, typed))
               {
                  reason = byte_walk;
                  return false;
               }
               cur = AT->getElementType();
            }
            else
            {
               reason = "an address computation indexes into a scalar";
               return false;
            }
         }
         P = Q;
         return true;
      }

      bool addAccess(Instruction& I, Type* type, const Position& P, bool inbounds)
      {
         Position Q = P;
         if(!descendTo(Q, type))
         {
            return false;
         }
         whole.insert(slotOf(Q, Q.size()));
         accesses.push_back(Access{&I, Q, inbounds});
         return true;
      }

      /// Maps every use of V, at position P, onto the type of the global. False when one of them is not a load, a
      /// store, a GEP or a pointer cast, or cannot be mapped.
      bool visit(Value& V, const Position& P, bool inbounds)
      {
         for(auto& U : V.uses())
         {
            const auto user = U.getUser();
            if(const auto LI = dyn_cast<LoadInst>(user))
            {
               if(!LI->isSimple())
               {
                  return fail("it has a volatile or atomic access", LI);
               }
               if(!addAccess(*LI, LI->getType(), P, inbounds))
               {
                  return fail(mismatch(P, LI->getType()), LI);
               }
            }
            else if(const auto SI = dyn_cast<StoreInst>(user))
            {
               if(U.getOperandNo() != SI->getPointerOperandIndex())
               {
                  return fail(transform_remarks::describeEscape(*SI, &V), SI);
               }
               if(!SI->isSimple())
               {
                  return fail("it has a volatile or atomic access", SI);
               }
               if(!addAccess(*SI, SI->getValueOperand()->getType(), P, inbounds))
               {
                  return fail(mismatch(P, SI->getValueOperand()->getType()), SI);
               }
            }
            else if(const auto GEP = dyn_cast<GEPOperator>(user))
            {
               Position Q = P;
               if(GEP->getPointerOperand() != &V)
               {
                  return fail(transform_remarks::describeEscape(*user, &V), user);
               }
               std::string reason;
               if(!applyGEP(*GEP, Q, reason))
               {
                  return fail(reason, user);
               }
               if(const auto I = dyn_cast<Instruction>(user))
               {
                  chain.push_back(I);
               }
               if(!visit(*user, Q, inbounds && GEP->isInBounds()))
               {
                  return false;
               }
            }
            else if(isa<BitCastOperator>(user))
            {
               // A cast between opaque pointers does not move the position; one between typed pointers moves it to
               // the object of the new pointee type at the same address.
               const auto pointee = pointeeType(user->getType());
               Position Q = P;
               if(!user->getType()->isPointerTy() || (pointee && !descendTo(Q, pointee)) ||
                  (!pointee && pointeeType(V.getType())))
               {
                  // With typed pointers the copy of a whole record goes through a cast to i8*.
                  for(const auto cast_user : user->users())
                  {
                     if(transform_remarks::isWholeCopy(*cast_user))
                     {
                        return fail(transform_remarks::describeEscape(*cast_user, user), user);
                     }
                  }
                  // A cast to an integer as wide as the record at that position: a copy of the whole record.
                  if(pointee && coversWholeRecord(P, pointee))
                  {
                     return fail(whole_record, user);
                  }
                  return fail("its address is converted to a pointer to an object of another type", user);
               }
               if(const auto I = dyn_cast<Instruction>(user))
               {
                  chain.push_back(I);
               }
               if(!visit(*user, Q, inbounds))
               {
                  return false;
               }
            }
            else
            {
               return fail(transform_remarks::describeEscape(*user, &V), user);
            }
         }
         return true;
      }

      static constexpr const char* whole_record =
          "a record in it is read or written as a whole (an assignment of the whole struct, which LLVM turns into "
          "one access as wide as the record), so its fields cannot be separated";

      /// True when an access of type T at P covers exactly a record there, or one of the records that start there.
      bool coversWholeRecord(const Position& P, Type* T) const
      {
         if(!T->isSized())
         {
            return false;
         }
         const auto bytes = static_cast<uint64_t>(DL.getTypeStoreSize(T));
         for(auto cur = typeAt(root, P, P.size());;)
         {
            if(const auto ST = dyn_cast<StructType>(cur); ST && !ST->isOpaque() && ST->getNumElements() != 0)
            {
               if(static_cast<uint64_t>(DL.getTypeStoreSize(ST)) == bytes)
               {
                  return true;
               }
               cur = ST->getElementType(0);
            }
            else if(const auto AT = dyn_cast<ArrayType>(cur); AT && AT->getNumElements() != 0)
            {
               cur = AT->getElementType();
            }
            else
            {
               return false;
            }
         }
      }

      std::string mismatch(const Position& P, Type* T) const
      {
         if(coversWholeRecord(P, T))
         {
            return whole_record;
         }
         std::string type;
         raw_string_ostream os(type);
         T->print(os);
         return "an access as " + os.str() +
                " does not match a field at its offset (the bytes of the object are reinterpreted as another type)";
      }

      /// The number of steps of P up to the object it ends in once the global is split: the first position, from the
      /// root, that is accessed as a whole or holds no struct to split.
      size_t leafDepth(const Position& P) const
      {
         for(size_t i = 0; i < P.size(); ++i)
         {
            if(whole.count(slotOf(P, i)) || !containsStruct(typeAt(root, P, i)))
            {
               return i;
            }
         }
         return P.size();
      }
   };

   /// One object of the split global: a field with the array dimensions above it, or one element of a scalar field.
   struct Piece
   {
      Slot slot;
      std::vector<int64_t> element;
      bool operator<(const Piece& other) const
      {
         return slot != other.slot ? slot < other.slot : element < other.element;
      }
   };

   /// The array dimensions of the steps of P before depth around the type of the object at depth.
   Type* pieceType(Type* root, const Position& P, size_t depth, bool scalar)
   {
      auto T = typeAt(root, P, depth);
      if(scalar)
      {
         return T;
      }
      for(size_t i = depth; i-- > 0;)
      {
         if(!P[i].isStruct())
         {
            T = ArrayType::get(T, cast<ArrayType>(P[i].container)->getNumElements());
         }
      }
      return T;
   }

   /// The initial value of a piece, from the initializer of the global; null when it cannot be read.
   Constant* pieceInit(Constant* C, Type* T, const Slot& slot, size_t i, const std::vector<int64_t>& element, size_t e)
   {
      if(!C)
      {
         return nullptr;
      }
      if(i == slot.size())
      {
         return C;
      }
      if(slot[i] >= 0)
      {
         const auto ST = cast<StructType>(T);
         return pieceInit(C->getAggregateElement(static_cast<unsigned>(slot[i])),
                          ST->getElementType(static_cast<unsigned>(slot[i])), slot, i + 1, element, e);
      }
      const auto AT = cast<ArrayType>(T);
      if(AT->getNumElements() == 0)
      {
         return nullptr;
      }
      if(e < element.size())
      {
         return pieceInit(C->getAggregateElement(static_cast<unsigned>(element[e])), AT->getElementType(), slot, i + 1,
                          element, e + 1);
      }
      std::vector<Constant*> elements;
      Type* element_type = nullptr;
      for(uint64_t k = 0; k < AT->getNumElements(); ++k)
      {
         const auto init =
             pieceInit(C->getAggregateElement(static_cast<unsigned>(k)), AT->getElementType(), slot, i + 1, element, e);
         if(!init)
         {
            return nullptr;
         }
         element_type = init->getType();
         elements.push_back(init);
      }
      return ConstantArray::get(ArrayType::get(element_type, AT->getNumElements()), elements);
   }

   Value* materializeIndex(const Step& step, IRBuilder<>& B, IntegerType* index_type)
   {
      if(step.isStruct())
      {
         return ConstantInt::get(Type::getInt32Ty(step.container->getContext()), step.field());
      }
      const auto C = step.constantIndex();
      if(C >= 0)
      {
         return ConstantInt::get(index_type, static_cast<uint64_t>(C));
      }
      // The zero indices of the GEPs that only reached the element add nothing.
      SmallVector<Value*, 2> addends;
      for(const auto addend : step.addends)
      {
         if(!isa<ConstantInt>(addend) || !cast<ConstantInt>(addend)->isZero())
         {
            addends.push_back(addend);
         }
      }
      if(addends.size() == 1)
      {
         return addends.front();
      }
      // A GEP sign-extends or truncates each index to the index width of the pointer before adding it.
      Value* sum = nullptr;
      for(const auto addend : addends)
      {
         const auto value = B.CreateSExtOrTrunc(addend, index_type);
         sum = sum ? B.CreateAdd(sum, value) : value;
      }
      return sum;
   }

   /// The alignment the address of an access is known to have in the piece: the alignment of the piece, reduced by
   /// the constant offset and by the stride of every variable index.
   Align provenAlignment(const DataLayout& DL, const GlobalVariable& NG, ArrayRef<Value*> indices)
   {
      auto alignment = NG.getAlign().valueOrOne();
      uint64_t offset = 0;
      Type* T = NG.getValueType();
      for(size_t i = 1; i < indices.size(); ++i)
      {
         if(const auto ST = dyn_cast<StructType>(T))
         {
            const auto field = static_cast<unsigned>(cast<ConstantInt>(indices[i])->getZExtValue());
            offset += static_cast<uint64_t>(DL.getStructLayout(ST)->getElementOffset(field));
            T = ST->getElementType(field);
            continue;
         }
         const auto element = cast<ArrayType>(T)->getElementType();
         const auto stride = static_cast<uint64_t>(DL.getTypeAllocSize(element));
         if(const auto C = dyn_cast<ConstantInt>(indices[i]))
         {
            offset += C->getZExtValue() * stride;
         }
         else if(stride)
         {
            alignment = commonAlignment(alignment, stride);
         }
         T = element;
      }
      return commonAlignment(alignment, offset);
   }

   void setAccessAlignment(Instruction& I, Align alignment)
   {
      if(const auto LI = dyn_cast<LoadInst>(&I))
      {
         LI->setAlignment(std::min(LI->getAlign(), alignment));
      }
      else
      {
         const auto SI = cast<StoreInst>(&I);
         SI->setAlignment(std::min(SI->getAlign(), alignment));
      }
   }

   std::string pieceName(const GlobalVariable& G, const Piece& piece)
   {
      std::string name = G.getName().str() + ".f";
      bool first = true;
      for(const auto field : piece.slot)
      {
         if(field >= 0)
         {
            name += (first ? "" : "_") + std::to_string(field);
            first = false;
         }
      }
      for(const auto index : piece.element)
      {
         name += "." + std::to_string(index);
      }
      return name;
   }

   /// The globals the pass would look at if they held no union.
   bool candidateButUnions(const GlobalVariable& G)
   {
      return G.hasLocalLinkage() && !G.isThreadLocal() && !G.isExternallyInitialized() && !G.hasSection() &&
             G.hasInitializer() && G.getName().substr(0, 5) != "llvm." && containsStruct(G.getValueType());
   }

   bool candidate(const GlobalVariable& G)
   {
      return candidateButUnions(G) && !containsUnion(G.getValueType());
   }

   void remarkNotSplit(const GlobalVariable& G, const std::string& why, const User* where)
   {
      if(!transform_remarks::enabled() || why.empty())
      {
         return;
      }
      // A use by a constant expression is located at the first instruction that uses it.
      const auto I = where ? transform_remarks::firstInstruction(*where) : nullptr;
      transform_remarks::emitForGlobal("static-field-split", G, I ? I->getFunction() : nullptr, I,
                                       std::string(G.isConstant() ? "constant " : "static ") +
                                           transform_remarks::objectName(G) +
                                           " is not split into one object per field: " + why);
   }

   bool splitGlobal(GlobalVariable& G)
   {
      auto& M = *G.getParent();
      const auto& DL = M.getDataLayout();
      G.removeDeadConstantUsers();
      GlobalUses uses(DL, G.getValueType(), cast<IntegerType>(DL.getIndexType(G.getType())));
      if(!uses.visit(G, Position(), true))
      {
         remarkNotSplit(G, uses.why, uses.why_user);
         return false;
      }
      if(uses.accesses.empty())
      {
         return false;
      }
      const auto root = uses.rootType();

      // The pieces: one per field slot, and one per element for the scalar fields accessed with constant indices.
      std::map<Slot, bool> scalar_slot;
      for(auto& access : uses.accesses)
      {
         access.depth = uses.leafDepth(access.position);
         const auto slot = slotOf(access.position, access.depth);
         const auto T = typeAt(root, access.position, access.depth);
         bool scalar =
             (T->isIntegerTy() || T->isFloatingPointTy() || T->isPointerTy()) && access.depth == access.position.size();
         uint64_t elements = 1;
         for(size_t i = 0; scalar && i < access.depth; ++i)
         {
            const auto& step = access.position[i];
            if(!step.isStruct())
            {
               const auto n = cast<ArrayType>(step.container)->getNumElements();
               const auto index = step.constantIndex();
               elements *= n;
               scalar = index >= 0 && static_cast<uint64_t>(index) < n && elements <= StaticFieldSplitMaxScalars;
            }
         }
         const auto it = scalar_slot.find(slot);
         scalar_slot[slot] = it == scalar_slot.end() ? scalar : it->second && scalar;
      }
      std::map<Piece, std::vector<Access*>> pieces;
      for(auto& access : uses.accesses)
      {
         Piece piece{slotOf(access.position, access.depth), {}};
         if(scalar_slot.at(piece.slot))
         {
            for(size_t i = 0; i < access.depth; ++i)
            {
               if(!access.position[i].isStruct())
               {
                  piece.element.push_back(access.position[i].constantIndex());
               }
            }
         }
         pieces[piece].push_back(&access);
      }
      // Only a split of a struct is worth it: the arrays without structs are left to the array partitioning.
      if(scalar_slot.size() < 2)
      {
         // A single piece that still holds a record: the record is accessed as a whole somewhere.
         if(transform_remarks::enabled())
         {
            for(const auto& access : uses.accesses)
            {
               if(containsStruct(typeAt(root, access.position, access.depth)))
               {
                  remarkNotSplit(G,
                                 "a record in it is read or written as a whole (an assignment or a copy of the whole "
                                 "struct, for example), so its fields cannot be separated",
                                 access.I);
                  break;
               }
            }
         }
         return false;
      }

      // Every initial value first: nothing changes when one of them cannot be read.
      std::map<Piece, Constant*> inits;
      for(const auto& [piece, accesses] : pieces)
      {
         const auto& P = accesses.front()->position;
         const auto depth = accesses.front()->depth;
         const auto T = pieceType(root, P, depth, !piece.element.empty() || scalar_slot.at(piece.slot));
         auto init = G.getInitializer();
         Constant* value = nullptr;
         if(init->isNullValue())
         {
            value = Constant::getNullValue(T);
         }
         else if(isa<UndefValue>(init))
         {
            value = UndefValue::get(T);
         }
         else
         {
            value = pieceInit(init, root, piece.slot, 0, piece.element, 0);
         }
         if(!value || value->getType() != T)
         {
            remarkNotSplit(G, "its initial value cannot be divided by field", nullptr);
            return false;
         }
         inits[piece] = value;
      }

      for(auto& [piece, accesses] : pieces)
      {
         const auto init = inits.at(piece);
         // The accesses keep their alignment only as far as the new layout guarantees it.
         const auto alignment = std::max(G.getAlign().valueOrOne(), DL.getABITypeAlign(init->getType()));
         const auto NG = new GlobalVariable(M, init->getType(), G.isConstant(), G.getLinkage(), init,
                                            pieceName(G, piece), &G, G.getThreadLocalMode(), G.getAddressSpace());
         NG->setUnnamedAddr(G.getUnnamedAddr());
         NG->setAlignment(alignment);
         const auto scalar = scalar_slot.at(piece.slot);
         for(const auto access : accesses)
         {
            Value* pointer = NG;
            auto proven = NG->getAlign().valueOrOne();
            if(!scalar)
            {
               IRBuilder<> B(access->I);
               SmallVector<Value*, 8> indices{ConstantInt::get(uses.indexType(), 0)};
               for(size_t i = 0; i < access->position.size(); ++i)
               {
                  const auto& step = access->position[i];
                  if(i >= access->depth || !step.isStruct())
                  {
                     indices.push_back(materializeIndex(step, B, uses.indexType()));
                  }
               }
               if(indices.size() > 1)
               {
                  pointer = access->inbounds ? B.CreateInBoundsGEP(NG->getValueType(), NG, indices) :
                                               B.CreateGEP(NG->getValueType(), NG, indices);
               }
               proven = provenAlignment(DL, *NG, indices);
            }
            setAccessAlignment(*access->I, proven);
            const auto operand =
                isa<LoadInst>(access->I) ? LoadInst::getPointerOperandIndex() : StoreInst::getPointerOperandIndex();
            access->I->setOperand(operand, pointer);
         }
         if(StaticFieldSplitReport)
         {
            errs() << "static-field-split: " << G.getName() << " -> " << NG->getName() << " : " << *NG->getValueType()
                   << ", " << accesses.size() << " accesses\n";
         }
      }
      for(auto it = uses.chain.rbegin(); it != uses.chain.rend(); ++it)
      {
         if((*it)->use_empty())
         {
            (*it)->eraseFromParent();
         }
      }
      G.removeDeadConstantUsers();
      if(G.use_empty())
      {
         G.eraseFromParent();
      }
      else
      {
         report_fatal_error("StaticFieldSplitPass: " + G.getName() + " keeps uses after the split");
      }
      return true;
   }
} // namespace

PreservedAnalyses StaticFieldSplitPass::run(Module& M, ModuleAnalysisManager&)
{
   if(!StaticFieldSplit)
   {
      return PreservedAnalyses::all();
   }
   std::vector<GlobalVariable*> globals;
   for(auto& G : M.globals())
   {
      if(candidate(G))
      {
         globals.push_back(&G);
      }
      else if(transform_remarks::enabled() && !G.use_empty() && candidateButUnions(G) &&
              containsUnion(G.getValueType()))
      {
         // Nothing for an array with a literal type: it has no field to split.
         remarkNotSplit(G, unionReason(G.getValueType(), "it holds"), *G.user_begin());
      }
   }
   bool changed = false;
   for(const auto G : globals)
   {
      changed |= splitGlobal(*G);
   }
   return changed ? PreservedAnalyses::none() : PreservedAnalyses::all();
}
#endif
