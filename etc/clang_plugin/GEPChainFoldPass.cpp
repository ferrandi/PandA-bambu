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
 *   Copyright (C) 2025-2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file GEPChainFoldPass.cpp
 * @brief Flatten GEP chains into GEPs rooted at the object, inside CSROA.
 *
 * @author Tommaso Fellegara <tommaso.fellegara@polimi.it>
 *
 * CSROA reads the indices of a GEP rooted at a partitioned object as per-dimension coordinates
 * and ignores any GEP chained on it.
 * This pass flattens a GEP instruction into the GEP it is chained on. That root can be an instruction
 * or a constant expression: a partitioned global reaches here as `gep i32, (gep [N x i32] @g, 0, 0), %i`.
 *
 * It also gives back one index per dimension to the GEPs of a partitioned object that LLVM leaves without them: the
 * byte offsets LLVM 19 folds constant GEPs into (`getelementptr i8, ptr %buf, i32 4` for `buf[1]`), a GEP that lacks
 * its trailing zeros or starts from a row, and the same on an argument, whose GEP CSROA would otherwise read as
 * elements of the GEP's own type.
 */
#ifndef NDEBUG
#define NDEBUG
#endif

#include "GEPChainFoldPass.hpp"
#include "ArrPart.hpp"
#include "TransformRemarks.hpp"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/Config/llvm-config.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/Transforms/Utils/Local.h"
#include <llvm/IR/DataLayout.h>
#if LLVM_VERSION_MAJOR >= 16
#include "llvm/Support/KnownBits.h"
#include "llvm/Support/MathExtras.h"

#include <optional>
#endif

#include "debug_print.hpp"

using namespace llvm;

namespace
{

Value* createConcatenateGEPs(const DataLayout& DL, GEPOperator* rootGep, GetElementPtrInst* nextGep)
{
   IRBuilder<> B(nextGep);
   Value* firstIdx = nextGep->indices().begin()->get();
   auto* firstIdxConst = dyn_cast<ConstantInt>(firstIdx);

   SmallVector<Value*, 8> indices;
   Value* newGep;
   // Case when the nextGep starts with 0
   if (firstIdxConst && firstIdxConst->isZero())
   {
      indices.append(rootGep->idx_begin(), rootGep->idx_end());
      indices.append(nextGep->idx_begin() + 1, nextGep->idx_end());

      newGep = B.CreateGEP(rootGep->getSourceElementType(), rootGep->getPointerOperand(), indices);
   }
   else
   {
      // General case
      indices.append(rootGep->idx_begin(), rootGep->idx_end() - 1);
#if LLVM_VERSION_MAJOR >= 7
      Type* idxIntegerTy = DL.getIndexType(rootGep->getPointerOperandType());
#else
      Type* idxIntegerTy = DL.getIntPtrType(rootGep->getPointerOperandType());
#endif
      Value* lastIdxVal = B.CreateSExtOrTrunc(*(rootGep->idx_end() - 1), idxIntegerTy);
      Value* firstIdxVal = B.CreateSExtOrTrunc(*nextGep->idx_begin(), idxIntegerTy);
      auto* add = B.CreateAdd(lastIdxVal, firstIdxVal);
      indices.push_back(add);
      indices.append(nextGep->idx_begin() + 1, nextGep->idx_end());

      newGep = B.CreateGEP(rootGep->getSourceElementType(), rootGep->getPointerOperand(), indices);
   }

   nextGep->replaceAllUsesWith(newGep);
   LLVM_DEBUG(nextGep->print(dbgs()));
   return newGep;
}

bool lastIndexCountsElements(GEPOperator* gep)
{
   if(gep->getNumIndices() == 1)
   {
      return true;
   }
   SmallVector<Value*, 4> prefix(gep->idx_begin(), gep->idx_end() - 1);
   return isa<ArrayType>(GetElementPtrInst::getIndexedType(gep->getSourceElementType(), prefix));
}

/// The type `gep` points to. Computed from the indices: GEPOperator has no getResultElementType on every
/// supported LLVM version.
Type* resultElementType(GEPOperator* gep)
{
   SmallVector<Value*, 4> indices(gep->idx_begin(), gep->idx_end());
   return GetElementPtrInst::getIndexedType(gep->getSourceElementType(), indices);
}

#if LLVM_VERSION_MAJOR >= 16
/// A constant offset chained on a GEP of a partitioned object that does not step through the type the root reaches,
/// as `gep i8, (gep [8 x S], %s, 0, %m), 4` for s[m].im with LLVM 19: the GEP of the root's type that addresses the
/// same place, its indices extended through that type. Null when the offset does not fall on one of its elements.
Value* foldConstantOffset(const DataLayout& DL, GEPOperator* rootGep, GetElementPtrInst* nextGep)
{
   Type* reached = resultElementType(rootGep);
   if(nextGep->getNumIndices() != 1 || !nextGep->hasAllConstantIndices() || reached == nullptr || !reached->isSized())
   {
      return nullptr;
   }
   APInt offset(DL.getIndexTypeSizeInBits(nextGep->getType()), 0);
   if(!nextGep->accumulateConstantOffset(DL, offset))
   {
      return nullptr;
   }
   Type* elemTy = reached;
   SmallVector<APInt> apIndices = DL.getGEPIndicesForOffset(elemTy, offset);
   if(!offset.isZero() || apIndices.empty() || (!apIndices.front().isZero() && !lastIndexCountsElements(rootGep)))
   {
      return nullptr;
   }
   IRBuilder<> B(nextGep);
   SmallVector<Value*, 8> indices(rootGep->idx_begin(), rootGep->idx_end());
   if(!apIndices.front().isZero())
   {
      Value* last = indices.back();
      const unsigned width = last->getType()->getIntegerBitWidth();
      indices.back() = B.CreateAdd(last, ConstantInt::get(last->getType(), apIndices.front().sextOrTrunc(width)));
   }
   for(auto it = std::next(apIndices.begin()); it != apIndices.end(); ++it)
   {
      indices.push_back(B.getInt32(static_cast<uint32_t>(it->getZExtValue())));
   }
   Value* newGep = rootGep->isInBounds() && nextGep->isInBounds() ?
                       B.CreateInBoundsGEP(rootGep->getSourceElementType(), rootGep->getPointerOperand(), indices) :
                       B.CreateGEP(rootGep->getSourceElementType(), rootGep->getPointerOperand(), indices);
   nextGep->replaceAllUsesWith(newGep);
   return newGep;
}
#endif

/// Fold nextGep into the GEP it is chained on, when that GEP addresses a partitioned memory. Driven by the
/// chained GEP, which is always an instruction of F, rather than by the root, whose users can span the module
/// when it is a constant expression. Returns the GEP that replaces nextGep, or null.
Value* processGEP(const DataLayout& DL, GetElementPtrInst* nextGep, ArrPartCtx& arrPartCtx,
                  SmallVector<WeakTrackingVH, 8>& possibleDeadInsts)
{
   auto* rootGep = dyn_cast<GEPOperator>(nextGep->getPointerOperand());
   if (!rootGep || !isPartitionedMemory(getUnderlyingObjectCompat(rootGep->getPointerOperand(), DL), arrPartCtx,
                                        *nextGep->getFunction()))
      return nullptr;
   if (!lastIndexCountsElements(rootGep) || resultElementType(rootGep) != nextGep->getSourceElementType())
   {
#if LLVM_VERSION_MAJOR >= 16
      Value* newGep = foldConstantOffset(DL, rootGep, nextGep);
      if (newGep != nullptr)
         possibleDeadInsts.push_back(nextGep);
      return newGep;
#else
      return nullptr;
#endif
   }

   LLVM_DEBUG({
      dbgs() << " The following GEP can be concatenated\n";
      dbgs() << "  ";
      rootGep->print(dbgs());
      dbgs() << "  ";
      nextGep->print(dbgs());
      dbgs() << "  =>  ";
   });
   Value* newGep = createConcatenateGEPs(DL, rootGep, nextGep);
   LLVM_DEBUG(dbgs() << "\n");
   possibleDeadInsts.push_back(nextGep);
   return newGep;
}

#if LLVM_VERSION_MAJOR >= 16
// The GEPs that address an element of a partitioned object without one index per dimension, which CSROA cannot map
// to a bank. LLVM 19 folds a constant GEP into a byte offset from the object (`getelementptr i8, ptr %buf, i32 4` for
// buf[1]); LLVM also drops the trailing zeros of a GEP (m, 0, i for m[i][0]) and starts one from a row of the object
// (gep [4 x i32], m, 0, j for m[0][j]). Only opaque pointers give such a GEP the object itself as base: with typed
// pointers it goes through a cast of the object, and none of this applies.

/// How the GEPs of a partitioned object address it. An alloca or a global: from the object, of type objTy, so with a
/// leading zero index. An argument: from its first element, an array argument having decayed to a pointer to it, so
/// without that index; objTy is then built from the type its accesses use and the dimensions of the pragma.
struct ObjectShape
{
   ArrayType* objTy = nullptr;
   bool fromBase = true;
};

/// The GEP of the object's type that addresses the same place as some GEP: its indices from the object, with the
/// leading zero also for an argument, down to a scalar, and the type each prefix addresses (types[k] after
/// indices[0..k]). A use takes the indices up to the depth it needs: origDepth is the depth the original GEP
/// addresses, and minDepth the shallowest that addresses the same place, the indices after it being zeros.
struct TypedPath
{
   SmallVector<Value*, 6> indices;
   SmallVector<Type*, 6> types;
   unsigned origDepth = 0;
   unsigned minDepth = 0;
};

/// The types the indices of path address from objTy, which it then follows with zeros down to a scalar: false when
/// an index goes through anything else than an array or a struct.
bool completePath(ArrayType* objTy, TypedPath& path)
{
   path.types.push_back(objTy);
   for(auto it = std::next(path.indices.begin()); it != path.indices.end(); ++it)
   {
      Type* t = path.types.back();
      if(auto* AT = dyn_cast<ArrayType>(t))
      {
         path.types.push_back(AT->getElementType());
         continue;
      }
      auto* ST = dyn_cast<StructType>(t);
      auto* field = dyn_cast<ConstantInt>(*it);
      if(ST == nullptr || field == nullptr || field->getZExtValue() >= ST->getNumElements())
      {
         return false;
      }
      path.types.push_back(ST->getElementType(static_cast<unsigned>(field->getZExtValue())));
   }
   path.origDepth = static_cast<unsigned>(path.types.size() - 1);
   path.minDepth = path.origDepth;
   while(path.minDepth > 0)
   {
      auto* index = dyn_cast<ConstantInt>(path.indices[path.minDepth]);
      if(index == nullptr || !index->isZero())
      {
         break;
      }
      --path.minDepth;
   }
   auto* zero = ConstantInt::get(Type::getInt32Ty(objTy->getContext()), 0);
   while(true)
   {
      Type* t = path.types.back();
      if(auto* AT = dyn_cast<ArrayType>(t))
      {
         path.types.push_back(AT->getElementType());
      }
      else if(auto* ST = dyn_cast<StructType>(t); ST != nullptr && ST->getNumElements() != 0)
      {
         path.types.push_back(ST->getElementType(0));
      }
      else
      {
         return !t->isAggregateType();
      }
      path.indices.push_back(zero);
   }
}

/// The typed path of gep from an object of the given shape, or nothing. A byte offset known only at run time is
/// split into one index per dimension, by instructions built at B.
std::optional<TypedPath> typedPathOf(const DataLayout& DL, GEPOperator* gep, const ObjectShape& shape, IRBuilder<>& B,
                                     SmallVector<WeakTrackingVH, 8>& possibleDeadInsts)
{
   ArrayType* objTy = shape.objTy;
   Type* src = gep->getSourceElementType();
   TypedPath path;
   if(gep->getNumIndices() == 0)
   {
      return std::nullopt;
   }
   if(src == objTy)
   {
      // From the object already: only its trailing zeros may be missing. On an argument, the array passed by
      // reference (int (&a)[8]), whose GEP keeps the leading zero.
      auto* leading = dyn_cast<ConstantInt>(*gep->idx_begin());
      if(leading == nullptr || !leading->isZero())
      {
         return std::nullopt;
      }
      path.indices.append(gep->idx_begin(), gep->idx_end());
   }
   else if(src == objTy->getElementType())
   {
      // From the first element: the shape of an argument, and of m[0][j] on an alloca or a global.
      path.indices.push_back(B.getInt32(0));
      path.indices.append(gep->idx_begin(), gep->idx_end());
   }
   else if(gep->hasAllConstantIndices())
   {
      APInt offset(DL.getIndexTypeSizeInBits(gep->getType()), 0);
      if(!gep->accumulateConstantOffset(DL, offset) || offset.isNegative())
      {
         return std::nullopt;
      }
      Type* elemTy = objTy;
      SmallVector<APInt> apIndices = DL.getGEPIndicesForOffset(elemTy, offset);
      if(!offset.isZero() || apIndices.empty() || !apIndices.front().isZero())
      {
         return std::nullopt;
      }
      for(const auto& idx : apIndices)
      {
         path.indices.push_back(B.getInt32(static_cast<uint32_t>(idx.getZExtValue())));
      }
   }
   else
   {
      // An offset known at run time, as p = c ? &buf[1] : &buf[2] or a pointer loop over the array leave it: in
      // bounds of the object, so not negative, and split by the size of each dimension. In bounds because the GEP
      // says so, or because it is loaded or stored through, which the code processed is assumed to do inside the
      // object. Only through arrays, down to elements the offset is a multiple of.
      Type* leaf = getArrayBaseType(objTy);
      const uint64_t srcSize = DL.getTypeAllocSize(src);
      const uint64_t leafSize = DL.getTypeAllocSize(leaf);
      Value* index = *gep->idx_begin();
      const bool inBounds = gep->isInBounds() || llvm::any_of(gep->uses(), [](const Use& U) {
                               return isa<LoadInst>(U.getUser()) ||
                                      (isa<StoreInst>(U.getUser()) &&
                                       U.getOperandNo() == StoreInst::getPointerOperandIndex());
                            });
      if(gep->getNumIndices() != 1 || !inBounds || leaf->isAggregateType() || leafSize == 0 || srcSize == 0)
      {
         return std::nullopt;
      }
      const bool multiple = srcSize % leafSize == 0 ||
                            (srcSize == 1 && isPowerOf2_64(leafSize) &&
                             computeKnownBits(index, DL).countMinTrailingZeros() >= Log2_64(leafSize));
      if(!multiple)
      {
         return std::nullopt;
      }
      auto track = [&](Value* v) {
         if(auto* I = dyn_cast<Instruction>(v))
         {
            possibleDeadInsts.push_back(I);
         }
         return v;
      };
      Value* rest = srcSize == 1 ? index : track(B.CreateMul(index, ConstantInt::get(index->getType(), srcSize)));
      path.indices.push_back(B.getInt32(0));
      for(auto* AT = objTy; AT != nullptr; AT = dyn_cast<ArrayType>(AT->getElementType()))
      {
         const uint64_t stride = DL.getTypeAllocSize(AT->getElementType());
         auto* strideValue = ConstantInt::get(index->getType(), stride);
         const bool last = !isa<ArrayType>(AT->getElementType());
         if(isPowerOf2_64(stride))
         {
            path.indices.push_back(track(B.CreateLShr(rest, Log2_64(stride))));
            rest = last ? rest : track(B.CreateAnd(rest, stride - 1));
         }
         else
         {
            path.indices.push_back(track(B.CreateUDiv(rest, strideValue)));
            rest = last ? rest : track(B.CreateURem(rest, strideValue));
         }
      }
   }
   if(!completePath(objTy, path))
   {
      return std::nullopt;
   }
   return path;
}

/// A load or store of a whole scalar of type leaf.
bool wholeScalarAccess(const DataLayout& DL, Type* accessTy, Type* leaf)
{
   return !leaf->isAggregateType() && DL.getTypeStoreSize(accessTy) == DL.getTypeStoreSize(leaf);
}

/// The users of ptr that load or store through it a whole scalar of type leaf, and no other.
bool onlyScalarAccesses(const DataLayout& DL, Value* ptr, Type* leaf)
{
   return llvm::all_of(ptr->uses(), [&](const Use& U) {
      if(auto* L = dyn_cast<LoadInst>(U.getUser()))
      {
         return wholeScalarAccess(DL, L->getType(), leaf);
      }
      auto* S = dyn_cast<StoreInst>(U.getUser());
      return S != nullptr && U.getOperandNo() == StoreInst::getPointerOperandIndex() &&
             wholeScalarAccess(DL, S->getValueOperand()->getType(), leaf);
   });
}

/// The depth of path at which use U can take the typed GEP, or nothing. A load or a store takes the whole path, and
/// must access one scalar: CSROA does not look at the width of an access, and one wider than an element would span
/// two banks. A GEP chained on it, as `int* p = &buf[4]; p[k]` or `m[1][j]` reach CSROA, takes the path down to the
/// array it steps through, so that processGEP folds it into the typed GEP; its own accesses must be of one scalar as
/// well. Any other use, such as a call, takes the address at the depth of the original GEP, which CSROA then handles
/// as it does with typed pointers.
std::optional<unsigned> depthForUse(const DataLayout& DL, const Use& U, const TypedPath& path)
{
   const auto leafDepth = static_cast<unsigned>(path.types.size() - 1);
   User* user = U.getUser();
   if(auto* L = dyn_cast<LoadInst>(user))
   {
      return wholeScalarAccess(DL, L->getType(), path.types.back()) ? std::optional<unsigned>(leafDepth) : std::nullopt;
   }
   if(auto* S = dyn_cast<StoreInst>(user); S != nullptr && U.getOperandNo() == StoreInst::getPointerOperandIndex())
   {
      if(!wholeScalarAccess(DL, S->getValueOperand()->getType(), path.types.back()))
      {
         return std::nullopt;
      }
      return leafDepth;
   }
   auto* G = dyn_cast<GetElementPtrInst>(user);
   if(G == nullptr || U.getOperandNo() != GetElementPtrInst::getPointerOperandIndex())
   {
      return path.origDepth >= 1 ? std::optional<unsigned>(path.origDepth) : std::nullopt;
   }
   for(unsigned k = leafDepth; k >= std::max(path.minDepth, 1U); --k)
   {
      if(path.types[k] == G->getSourceElementType() && isa<ArrayType>(path.types[k - 1]))
      {
         Type* reached = resultElementType(cast<GEPOperator>(G));
         if(reached == nullptr || !onlyScalarAccesses(DL, G, reached))
         {
            return std::nullopt;
         }
         return k;
      }
   }
   return std::nullopt;
}

/// The GEP of the object's type down to depth of path, built at B.
Value* emitTypedGEP(IRBuilder<>& B, Value* base, const ObjectShape& shape, const TypedPath& path, unsigned depth,
                    bool inBounds)
{
   ArrayRef<Value*> indices(path.indices.data(), depth + 1);
   Type* src = shape.objTy;
   if(!shape.fromBase)
   {
      indices = indices.drop_front();
      src = shape.objTy->getElementType();
   }
   return inBounds ? B.CreateInBoundsGEP(src, base, indices) : B.CreateGEP(src, base, indices);
}

/// Moves each of uses of gep, whose base is a partitioned object of the given shape, onto the GEP of the object's
/// type it can take (depthForUse). Returns how many it moved.
unsigned retypeUses(const DataLayout& DL, GEPOperator* gep, const ObjectShape& shape, ArrayRef<Use*> uses,
                    IRBuilder<>& B, SmallVector<WeakTrackingVH, 8>& possibleDeadInsts)
{
   auto path = typedPathOf(DL, gep, shape, B, possibleDeadInsts);
   if(!path)
   {
      return 0;
   }
   // A GEP CSROA already reads is left to the uses that need no other depth.
   Type* src = gep->getSourceElementType();
   const bool native = shape.fromBase ? src == shape.objTy : src == shape.objTy->getElementType();
   SmallDenseMap<unsigned, Value*, 4> typedByDepth;
   unsigned moved = 0;
   for(Use* U : uses)
   {
      auto depth = depthForUse(DL, *U, *path);
      if(!depth || (native && *depth == path->origDepth))
      {
         continue;
      }
      Value*& typed = typedByDepth[*depth];
      if(typed == nullptr)
      {
         typed = emitTypedGEP(B, gep->getPointerOperand(), shape, *path, *depth, gep->isInBounds());
         if(auto* I = dyn_cast<Instruction>(typed))
         {
            possibleDeadInsts.push_back(I);
         }
      }
      U->set(typed);
      ++moved;
   }
   return moved;
}

/// The loads and stores whose address is ptr, directly or through phis and selects of it, as p = c ? &a[1] : &a[4].
/// Its other users are left out.
SmallVector<Instruction*, 8> accessesThrough(Value* ptr)
{
   SmallVector<Instruction*, 8> accesses;
   SmallPtrSet<Value*, 8> seen;
   SmallVector<Value*, 8> work{ptr};
   seen.insert(ptr);
   while(!work.empty())
   {
      Value* v = work.pop_back_val();
      for(Use& U : v->uses())
      {
         User* user = U.getUser();
         if(isa<LoadInst>(user) || (isa<StoreInst>(user) && U.getOperandNo() == StoreInst::getPointerOperandIndex()))
         {
            accesses.push_back(cast<Instruction>(user));
         }
         else if((isa<PHINode>(user) || (isa<SelectInst>(user) && U.getOperandNo() != 0)) && seen.insert(user).second)
         {
            work.push_back(user);
         }
      }
   }
   return accesses;
}

/// The type of the value a load or a store accesses.
Type* accessedType(const Instruction* access)
{
   if(auto* S = dyn_cast<StoreInst>(access))
   {
      return S->getValueOperand()->getType();
   }
   return access->getType();
}

/// The type of a partitioned argument as a whole, from the dimensions of its pragma and the type of its elements,
/// which its pointer does not carry. The element type is the first, in this order, of: the type the GEPs on it step
/// through, the element type of the object each caller passes, the type its accesses load and store. It must have
/// the size of an element of the parameter in architecture.xml, so that the int field accessed in an array of
/// structs is never taken for the element. Null when none qualifies.
ArrayType* argumentObjectType(const DataLayout& DL, Argument* arg, const std::vector<size_t>& dims,
                              ArrPartCtx& arrPartCtx, unsigned depth = 0)
{
   const uint64_t elemSize = getParamElemSizeInBytes(arrPartCtx, arg);
   if(dims.empty() || elemSize == 0)
   {
      return nullptr;
   }
   Type* fromGeps = nullptr;
   Type* fromAccesses = nullptr;
   bool gepsDisagree = false;
   bool accessesDisagree = false;
   auto note = [](Type*& seen, bool& disagree, Type* t) {
      if(seen == nullptr)
      {
         seen = t;
      }
      else if(seen != t)
      {
         disagree = true;
      }
   };
   // The accesses through a phi or a select count as well, as *p = x after p = c ? &a[1] : &a[4].
   auto noteAccesses = [&](Value* ptr) {
      for(Instruction* access : accessesThrough(ptr))
      {
         note(fromAccesses, accessesDisagree, accessedType(access));
      }
   };
   auto noteGep = [&](User* user, Value* ptr) {
      if(auto* G = dyn_cast<GetElementPtrInst>(user);
         G != nullptr && G->getPointerOperand() == ptr && !G->getSourceElementType()->isIntegerTy(8))
      {
         note(fromGeps, gepsDisagree, getArrayBaseType(G->getSourceElementType()));
      }
   };
   noteAccesses(arg);
   for(User* user : arg->users())
   {
      noteGep(user, arg);
      auto* G = dyn_cast<GetElementPtrInst>(user);
      if(G != nullptr && G->getPointerOperand() == arg && G->getSourceElementType()->isIntegerTy(8))
      {
         noteAccesses(G);
         for(User* gepUser : G->users())
         {
            noteGep(gepUser, G);
         }
      }
   }
   SmallVector<Type*, 4> candidates;
   if(fromGeps != nullptr && !gepsDisagree)
   {
      candidates.push_back(fromGeps);
   }
   // The object each caller passes: an array with the dimensions of the pragma, whose elements are those of arg.
   Function* F = arg->getParent();
   for(User* user : F->users())
   {
      auto* call = dyn_cast<CallBase>(user);
      if(call == nullptr || call->getCalledOperand() != F || arg->getArgNo() >= call->arg_size())
      {
         continue;
      }
      Value* object = getUnderlyingObjectCompat(call->getArgOperand(arg->getArgNo()), DL);
      Type* t = nullptr;
      if(auto* AI = dyn_cast<AllocaInst>(object))
      {
         t = AI->getAllocatedType();
      }
      else if(auto* GV = dyn_cast<GlobalVariable>(object))
      {
         t = GV->getValueType();
      }
      else if(auto* outer = dyn_cast<Argument>(object); outer != nullptr && depth < 4)
      {
         auto fn = arrPartCtx.fnTable.find(outer->getParent()->getName());
         if(fn != arrPartCtx.fnTable.end())
         {
            auto info = findPartInfoInContainer(outer, fn->second.args);
            if(info != fn->second.args.end())
            {
               t = argumentObjectType(DL, outer, info->getOrigTypeDims(), arrPartCtx, depth + 1);
            }
         }
      }
      for(size_t k = 0; t != nullptr && k < dims.size(); ++k)
      {
         auto* AT = dyn_cast<ArrayType>(t);
         t = AT != nullptr && AT->getNumElements() == dims[k] ? AT->getElementType() : nullptr;
      }
      if(t != nullptr)
      {
         candidates.push_back(t);
      }
   }
   if(fromAccesses != nullptr && !accessesDisagree)
   {
      candidates.push_back(fromAccesses);
   }
   for(Type* leaf : candidates)
   {
      if(!leaf->isSized() || DL.getTypeAllocSize(leaf) != elemSize)
      {
         continue;
      }
      for(auto dim = dims.rbegin(); dim != dims.rend(); ++dim)
      {
         leaf = ArrayType::get(leaf, *dim);
      }
      return cast<ArrayType>(leaf);
   }
   return nullptr;
}

using ArgumentShapes = DenseMap<const Argument*, ArrayType*>;

/// The shape of the partitioned object base, or nothing when its type is not known.
std::optional<ObjectShape> objectShape(Value* base, Function& F, ArrPartCtx& arrPartCtx, ArgumentShapes& argShapes)
{
   if(auto* AI = dyn_cast<AllocaInst>(base))
   {
      if(auto* AT = dyn_cast<ArrayType>(AI->getAllocatedType()))
      {
         return ObjectShape{AT, true};
      }
      return std::nullopt;
   }
   if(auto* GV = dyn_cast<GlobalVariable>(base))
   {
      if(auto* AT = dyn_cast<ArrayType>(GV->getValueType()))
      {
         return ObjectShape{AT, true};
      }
      return std::nullopt;
   }
   auto* arg = dyn_cast<Argument>(base);
   if(arg == nullptr)
   {
      return std::nullopt;
   }
   auto cached = argShapes.find(arg);
   if(cached == argShapes.end())
   {
      ArrayType* objTy = nullptr;
      auto fn = arrPartCtx.fnTable.find(F.getName());
      if(fn != arrPartCtx.fnTable.end())
      {
         auto info = findPartInfoInContainer(arg, fn->second.args);
         if(info != fn->second.args.end())
         {
            objTy = argumentObjectType(F.getParent()->getDataLayout(), arg, info->getOrigTypeDims(), arrPartCtx);
         }
      }
      cached = argShapes.try_emplace(arg, objTy).first;
   }
   if(cached->second == nullptr)
   {
      return std::nullopt;
   }
   return ObjectShape{cached->second, false};
}

/// CSROA reads the indices of a GEP on a partitioned argument as elements of the GEP's own type, so a GEP left on one
/// with another type than the argument's elements would silently select the wrong bank: report it instead. A GEP
/// chained on it that processGEP folds, as the stores through p + 4 after *(res++) = ... unrolled, is checked once
/// folded.
void checkArgumentGEP(GetElementPtrInst* gep, const std::optional<ObjectShape>& shape, ArrPartCtx& arrPartCtx)
{
   const bool folded = lastIndexCountsElements(cast<GEPOperator>(gep));
   Type* reached = resultElementType(cast<GEPOperator>(gep));
   if(llvm::all_of(gep->uses(), [&](const Use& U) {
         auto* G = dyn_cast<GetElementPtrInst>(U.getUser());
         return folded && G != nullptr && U.getOperandNo() == GetElementPtrInst::getPointerOperandIndex() &&
                G->getSourceElementType() == reached;
      }))
   {
      return;
   }
   Type* src = gep->getSourceElementType();
   bool wrong = false;
   if(shape)
   {
      wrong = src != shape->objTy->getElementType();
   }
   else if(src->isIntegerTy(8))
   {
      // The element type is not known: a byte offset is safe only into an array of bytes. That is not one when its
      // elements are wider in architecture.xml, even if bytes are accessed: ((char*)a)[4] is a byte of a[1], which
      // CSROA would take for a[4]. The accesses through a phi or a select of the GEP count as well.
      const uint64_t elemSize = getParamElemSizeInBytes(arrPartCtx, cast<Argument>(gep->getPointerOperand()));
      wrong = elemSize > 1 || llvm::any_of(accessesThrough(gep), [](const Instruction* access) {
                 return !accessedType(access)->isIntegerTy(8);
              });
   }
   if(wrong)
   {
      // An error on the source line, not a crash: the code is to change, as the access does not fit the partition.
      // It is an error in clang as well, whose in-process compiler turns a fatal error into a crash report.
      LLVM_DEBUG({
         dbgs() << "[CSROA] partitioned object: ";
         gep->getPointerOperand()->print(dbgs());
         dbgs() << "\n[CSROA] offending user: ";
         gep->print(dbgs());
         dbgs() << "\n";
      });
      auto* arg = cast<Argument>(gep->getPointerOperand());
      const std::string name = arg->hasName() ? "'" + arg->getName().str() + "'" : std::to_string(arg->getArgNo() + 1);
      // A constant offset outside the object, as a[9] on int a[8], which LLVM 19 turns into a byte offset: no bank
      // holds it, and CSROA says so in the same words when the GEP reaches it.
      const DataLayout& DL = gep->getModule()->getDataLayout();
      APInt offset(DL.getIndexTypeSizeInBits(gep->getType()), 0);
      const bool outside = shape && gep->accumulateConstantOffset(DL, offset) &&
                           (offset.isNegative() ||
                            offset.getZExtValue() >= DL.getTypeAllocSize(shape->objTy).getFixedValue());
      const std::string what =
          outside ? "a constant index of an access to a partitioned object is out of its bounds (parameter " + name +
                        ")" :
                    "GEP does not address an element of a partitioned argument (parameter " + name +
                        "), so the bank it reaches cannot be selected";
      gep->getContext().diagnose(DiagnosticInfoUnsupported(
          *gep->getFunction(), "Unsupported use of an array-partitioned object: " + what, gep->getDebugLoc()));
      // opt exits on the error; clang goes on after it and fails at the end, but the partitioning cannot run.
      arrPartCtx.rejected = true;
   }
}

/// Moves onto GEPs of the object's type the uses of a GEP of a partitioned object that I is, or that is the constant
/// expression operand of I, a GEP on a global (typedPathOf).
bool retypeObjectGEPs(const DataLayout& DL, Instruction& I, ArrPartCtx& arrPartCtx, ArgumentShapes& argShapes,
                      SmallVector<WeakTrackingVH, 8>& possibleDeadInsts)
{
#if LLVM_VERSION_MAJOR == 16
   // Typed pointers, as bambu runs LLVM 16: a GEP of another type goes through a cast of the object, and a GEP built
   // here of the object's type would not have the pointer type its uses expect.
   if(I.getContext().supportsTypedPointers())
   {
      return false;
   }
#endif
   Function& F = *I.getFunction();
   if(auto* gep = dyn_cast<GetElementPtrInst>(&I))
   {
      Value* base = gep->getPointerOperand();
      if(isPartitionedMemory(base, arrPartCtx, F))
      {
         auto shape = objectShape(base, F, arrPartCtx, argShapes);
         bool changed = false;
         if(shape)
         {
            SmallVector<Use*, 8> uses;
            for(Use& U : gep->uses())
            {
               uses.push_back(&U);
            }
            IRBuilder<> B(gep);
            changed = retypeUses(DL, cast<GEPOperator>(gep), *shape, uses, B, possibleDeadInsts) != 0;
         }
         if(isa<Argument>(base))
         {
            checkArgumentGEP(gep, shape, arrPartCtx);
         }
         if(changed && gep->use_empty())
         {
            possibleDeadInsts.push_back(gep);
         }
         return changed;
      }
   }
   bool changed = false;
   // A select or a phi of the object itself and of a GEP on it, as p = c ? &buf[0] : &buf[2]: the object is its
   // element 0, which CSROA reads from the GEP it is with typed pointers.
   if(isa<SelectInst>(I) || isa<PHINode>(I))
   {
      // A phi lists a block once per edge from it, as for two cases of a switch with the same destination: its
      // entries for that block must keep one value, so one GEP is built per object and incoming block.
      SmallDenseMap<std::pair<BasicBlock*, Value*>, Instruction*, 4> firsts;
      for(Use& U : I.operands())
      {
         Value* object = U.get();
         if((!isa<AllocaInst>(object) && !isa<GlobalVariable>(object)) ||
            !isPartitionedMemory(object, arrPartCtx, F) || llvm::none_of(I.operands(), [&](const Use& O) {
               auto* G = dyn_cast<GEPOperator>(O.get());
               return G != nullptr && G->getPointerOperand() == object;
            }))
         {
            continue;
         }
         auto shape = objectShape(object, F, arrPartCtx, argShapes);
         TypedPath path;
         path.indices.push_back(ConstantInt::get(Type::getInt32Ty(I.getContext()), 0));
         if(!shape || !completePath(shape->objTy, path))
         {
            continue;
         }
         // An instruction: a constant GEP of a global with only zero indices folds into the global itself.
         auto* phi = dyn_cast<PHINode>(&I);
         BasicBlock* incoming = phi != nullptr ? phi->getIncomingBlock(U) : nullptr;
         Instruction*& first = firsts[std::make_pair(incoming, object)];
         if(first == nullptr)
         {
            Instruction* insertBefore = incoming != nullptr ? incoming->getTerminator() : &I;
            first = GetElementPtrInst::CreateInBounds(shape->objTy, object, path.indices, object->getName() + ".first",
                                                      insertBefore);
            possibleDeadInsts.push_back(first);
         }
         U.set(first);
         changed = true;
      }
   }
   // A partitioned global: its GEP is a constant expression, retyped for this instruction only, whatever it does with
   // it (a select or a phi of &g[1] and &g[2] as well as a load), as the GEP of the global's type it is with typed
   // pointers.
   for(Use& U : I.operands())
   {
      auto* gep = dyn_cast<GEPOperator>(U.get());
      if(gep == nullptr || isa<Instruction>(gep) || !isPartitionedMemory(gep->getPointerOperand(), arrPartCtx, F))
      {
         continue;
      }
      if(auto shape = objectShape(gep->getPointerOperand(), F, arrPartCtx, argShapes))
      {
         // Nothing can be inserted before a phi: what its incoming value needs goes at the end of the block it comes
         // from.
         auto* phi = dyn_cast<PHINode>(&I);
         IRBuilder<> B(phi != nullptr ? phi->getIncomingBlock(U)->getTerminator() : &I);
         Use* use = &U;
         changed |= retypeUses(DL, gep, *shape, ArrayRef<Use*>(use), B, possibleDeadInsts) != 0;
      }
   }
   return changed;
}
#endif

/// How a partitioned object is laid out in its banks: its dimensions, the size of its leaf elements, and along each
/// dimension the run of consecutive indices that one bank keeps (the whole dimension for one that is not split).
struct BankLayout
{
   std::vector<size_t> dims;
   std::vector<uint64_t> runs;
   uint64_t leaf = 0;
};

/// The size of the leaf elements of a partitioned argument: from architecture.xml, else from its type with typed
/// pointers, else from the GEPs on it when they agree.
uint64_t argumentLeafSize(const DataLayout& DL, const Argument* arg, const ArrPartCtx& arrPartCtx)
{
   if(const uint64_t fromXml = getParamElemSizeInBytes(arrPartCtx, arg))
   {
      return fromXml;
   }
   Type* leaf = nullptr;
#if LLVM_VERSION_MAJOR < 16
   leaf = getArrayBaseType(arg->getType()->getPointerElementType());
#else
#if LLVM_VERSION_MAJOR == 16
   if(!arg->getType()->isOpaquePointerTy())
   {
      leaf = getArrayBaseType(arg->getType()->getNonOpaquePointerElementType());
   }
#endif
   for(const User* user : arg->users())
   {
      const auto* G = dyn_cast<GetElementPtrInst>(user);
      if(leaf != nullptr && G != nullptr && G->getPointerOperand() == arg &&
         getArrayBaseType(G->getSourceElementType()) != leaf && !G->getSourceElementType()->isIntegerTy(8))
      {
         return 0;
      }
      if(leaf == nullptr && G != nullptr && G->getPointerOperand() == arg && !G->getSourceElementType()->isIntegerTy(8))
      {
         leaf = getArrayBaseType(G->getSourceElementType());
      }
   }
#endif
   return leaf != nullptr && leaf->isSized() ? static_cast<uint64_t>(DL.getTypeAllocSize(leaf)) : 0;
}

/// The bank layout of an object of F partitioned by a request, when it is known.
bool bankLayout(const DataLayout& DL, const Value* base, const Function& F, ArrPartCtx& arrPartCtx, BankLayout& layout)
{
   const PartitionScheme* scheme = nullptr;
   const auto fromType = [&](Type* T) {
      if(auto* AT = dyn_cast<ArrayType>(T))
      {
         layout.dims = getDimsFromArrayType(AT);
         Type* element = getArrayBaseType(AT);
         layout.leaf = element->isSized() ? static_cast<uint64_t>(DL.getTypeAllocSize(element)) : 0;
      }
   };
   if(const auto* GV = dyn_cast<GlobalVariable>(base))
   {
      auto info = findPartInfoInContainer(GV, arrPartCtx.globalVars);
      if(info != arrPartCtx.globalVars.end())
      {
         scheme = &info->scheme;
         fromType(GV->getValueType());
      }
   }
   else if(auto fn = arrPartCtx.fnTable.find(F.getName()); fn != arrPartCtx.fnTable.end())
   {
      if(const auto* arg = dyn_cast<Argument>(base))
      {
         auto info = findPartInfoInContainer(arg, fn->second.args);
         if(info != fn->second.args.end())
         {
            scheme = &info->scheme;
            layout.dims = info->getOrigTypeDims();
            layout.leaf = argumentLeafSize(DL, arg, arrPartCtx);
         }
      }
      else if(const auto* AI = dyn_cast<AllocaInst>(base))
      {
         auto info = findPartInfoInContainer(AI, fn->second.allocs);
         if(info != fn->second.allocs.end())
         {
            scheme = &info->scheme;
            fromType(AI->getAllocatedType());
         }
      }
   }
   if(scheme == nullptr || layout.leaf == 0 || layout.dims.empty() || layout.dims.size() != scheme->size())
   {
      return false;
   }
   const auto banked = getPartitionedDimsFromScheme(layout.dims, *scheme);
   layout.runs.clear();
   for(size_t d = 0; d < layout.dims.size(); ++d)
   {
      switch((*scheme)[d].format)
      {
         case PartInfoFormat::BLOCK:
            // A bank keeps dims[d] / factor consecutive indices, as CSROA selects it.
            layout.runs.push_back(banked[d]);
            break;
         case PartInfoFormat::CYCLIC:
            layout.runs.push_back((*scheme)[d].factor > 1 ? 1 : layout.dims[d]);
            break;
         case PartInfoFormat::COMPLETE:
            layout.runs.push_back(1);
            break;
         default:
            layout.runs.push_back(layout.dims[d]);
            break;
      }
   }
   return true;
}

/// The underlying objects of a pointer, through phis and selects, with no limit on the steps.
SmallVector<const Value*, 4> underlyingObjects(Value* pointer, const DataLayout& DL)
{
   SmallVector<const Value*, 4> objects;
#if LLVM_VERSION_MAJOR >= 12
   getUnderlyingObjects(pointer, objects, nullptr, 0);
#elif LLVM_VERSION_MAJOR >= 9
   GetUnderlyingObjects(pointer, objects, DL, nullptr, 0);
#else
   SmallVector<Value*, 4> found;
   GetUnderlyingObjects(pointer, found, DL, nullptr, 0);
   objects.append(found.begin(), found.end());
#endif
   return objects;
}

/// Whether pointer is base plus a constant byte offset, given in offset.
bool constantOffsetFrom(const Value* base, Value* pointer, const DataLayout& DL, int64_t& offset)
{
   APInt accumulated(DL.getPointerSizeInBits(pointer->getType()->getPointerAddressSpace()), 0);
#if LLVM_VERSION_MAJOR >= 9
   const Value* stripped = pointer->stripAndAccumulateConstantOffsets(DL, accumulated, true);
#else
   const Value* stripped = pointer->stripAndAccumulateInBoundsConstantOffsets(DL, accumulated);
#endif
   if(stripped != base)
   {
      return false;
   }
   offset = accumulated.getSExtValue();
   return true;
}

/// Reports a load or a store on a partitioned object that reaches more than one of its banks: *(long long *)&a[2] on
/// int a[8] completely partitioned reaches a[2] and a[3], while the partitioning would redirect it to the bank of a[2]
/// alone and write past its element. At a constant offset the bytes it reaches are compared with the runs of indices
/// that the banks keep, so an access within a block of a block partitioning, or within a row of a matrix partitioned
/// by rows, is kept. At an offset known only at run time, through a phi for example, it may not be wider than an
/// element of the innermost dimension that is split. The error is at the source line of the access.
bool checkAccessWidths(const DataLayout& DL, Function& F, ArrPartCtx& arrPartCtx)
{
   bool wide = false;
   for(BasicBlock& BB : F)
   {
      for(Instruction& I : BB)
      {
         Value* pointer = nullptr;
         Type* accessed = nullptr;
         if(auto* L = dyn_cast<LoadInst>(&I))
         {
            pointer = L->getPointerOperand();
            accessed = L->getType();
         }
         else if(auto* S = dyn_cast<StoreInst>(&I))
         {
            pointer = S->getPointerOperand();
            accessed = S->getValueOperand()->getType();
         }
         else
         {
            continue;
         }
         const uint64_t size = DL.getTypeStoreSize(accessed);
         for(const Value* object : underlyingObjects(pointer, DL))
         {
            BankLayout layout;
            if(!isPartitionedMemory(object, arrPartCtx, F) || !bankLayout(DL, object, F, arrPartCtx, layout))
            {
               continue;
            }
            // The size of an element along each dimension.
            std::vector<uint64_t> element(layout.dims.size(), layout.leaf);
            for(size_t d = layout.dims.size() - 1; d > 0; --d)
            {
               element[d - 1] = element[d] * layout.dims[d];
            }
            int64_t offset = 0;
            const bool known = constantOffsetFrom(object, pointer, DL, offset);
            const uint64_t total = element.front() * layout.dims.front();
            // Out of the object: undefined behavior, which bambu assumes absent.
            if(known && (offset < 0 || static_cast<uint64_t>(offset) + size > total))
            {
               continue;
            }
            bool reachesTwo = false;
            uint64_t widest = 0;
            for(size_t d = 0; d < layout.dims.size() && !reachesTwo; ++d)
            {
               if(layout.runs[d] >= layout.dims[d])
               {
                  continue;
               }
               widest = element[d];
               if(known)
               {
                  // The first and the last byte must be in the same row of the dimension, and in the same run of
                  // indices that one bank keeps.
                  const uint64_t row = layout.dims[d] * element[d];
                  const uint64_t run = layout.runs[d] * element[d];
                  const uint64_t first = static_cast<uint64_t>(offset);
                  const uint64_t last = first + size - 1;
                  reachesTwo = first / row != last / row || (first % row) / run != (last % row) / run;
               }
               else
               {
                  reachesTwo = size > element[d];
               }
            }
            if(!reachesTwo)
            {
               continue;
            }
            const std::string name = transform_remarks::objectName(*object);
            const std::string what =
                known ?
                    "an access of " + std::to_string(size) + " bytes at byte " + std::to_string(offset) + " of " +
                        name + " reaches more than one of its banks" :
                    "an access of " + std::to_string(size) + " bytes to " + name + ", at an offset known at run time " +
                        "and wider than its elements of " + std::to_string(widest) +
                        " bytes along a partitioned dimension, can reach more than one of its banks";
            F.getContext().diagnose(DiagnosticInfoUnsupported(
                F, "Unsupported use of an array-partitioned object: " + what, I.getDebugLoc()));
            // opt exits on the error; clang goes on after it and fails at the end, but the partitioning cannot run.
            arrPartCtx.rejected = true;
            wide = true;
            break;
         }
      }
   }
   return wide;
}

}

bool llvm::runGEPChainFold(Function& F, ArrPartCtx& arrPartCtx)
{
   LLVM_DEBUG(dbgs() << "Started Pass: GEP Chain Fold\n");
   const DataLayout& DL = F.getParent()->getDataLayout();
   // Before the GEPs are rewritten: an access too wide for a bank is an error, and the partitioning does not run.
   if(checkAccessWidths(DL, F, arrPartCtx))
   {
      return false;
   }
   bool changed = false;
   SmallVector<WeakTrackingVH, 8> possibleDeadInsts;
#if LLVM_VERSION_MAJOR >= 16
   ArgumentShapes argShapes;
#endif
   ReversePostOrderTraversal<Function*> RPOT(&F);

   for (BasicBlock* BB : RPOT)
   {
      for (Instruction& I : *BB)
      {
#if LLVM_VERSION_MAJOR >= 16
         changed |= retypeObjectGEPs(DL, I, arrPartCtx, argShapes, possibleDeadInsts);
#endif
         auto* gep = dyn_cast<GetElementPtrInst>(&I);
         if (gep)
         {
            Value* folded = processGEP(DL, gep, arrPartCtx, possibleDeadInsts);
            changed |= folded != nullptr;
#if LLVM_VERSION_MAJOR >= 16
            // The folded GEP is built before I, so the walk has passed it: a byte offset chained on a byte offset,
            // as `int* p = buf + 1` walked by a pointer loop, gets its indices here.
            if(auto* foldedGep = dyn_cast_or_null<GetElementPtrInst>(folded))
            {
               changed |= retypeObjectGEPs(DL, *foldedGep, arrPartCtx, argShapes, possibleDeadInsts);
            }
#endif
         }
      }
   }

#if LLVM_VERSION_MAJOR >= 11
   RecursivelyDeleteTriviallyDeadInstructionsPermissive(possibleDeadInsts);
#else
   for(WeakTrackingVH& VH : possibleDeadInsts)
   {
      // a null handle is an instruction already deleted as the operand of an earlier one
      auto* I = dyn_cast_or_null<Instruction>(VH);
      if(I != nullptr && isInstructionTriviallyDead(I))
      {
         RecursivelyDeleteTriviallyDeadInstructions(I);
      }
   }
#endif
   LLVM_DEBUG(dbgs() << "Ended Pass: GEP Chain Fold\n");
   return changed;
}
