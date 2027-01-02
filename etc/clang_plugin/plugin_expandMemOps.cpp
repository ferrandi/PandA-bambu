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
 *   Copyright (C) 2018-2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file plugin_expandMemOps.cpp
 * @brief This pass expand memcpy, memset and memmove.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#ifndef NDEBUG
#define NDEBUG
#endif
#include "plugin_includes.hpp"

#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/IR/Type.h>
#include <llvm/InitializePasses.h>
#include <llvm/Pass.h>
#include <llvm/PassRegistry.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>
#include <llvm/Transforms/Scalar.h>
#include <llvm/Transforms/Utils/LoopUtils.h>
#include <llvm/Transforms/Utils/UnifyFunctionExitNodes.h>

#if PANDA_LLVM_CLANG_MAJOR >= 13
#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Passes/PassPlugin.h>
#include <llvm/Transforms/IPO/ArgumentPromotion.h>
#include <llvm/Transforms/IPO/GlobalOpt.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>
#include <llvm/Transforms/Utils/Mem2Reg.h>
#include <llvm/Transforms/Utils/UnifyFunctionExitNodes.h>
#if PANDA_LLVM_CLANG_MAJOR >= 16
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Transforms/Scalar/LowerAtomicPass.h>
#else
#include <llvm/Transforms/Scalar/LowerAtomic.h>
#endif
#else
#include <llvm/Transforms/IPO/PassManagerBuilder.h>
#endif

#include <llvm/Analysis/LoopInfo.h>
#include <llvm/IR/Dominators.h>

#include <cxxabi.h>
#include <pugixml.hpp>

#include <cstdlib>
#include <set>
#include <string>

#define PEEL_THRESHOLD 16

/// Maximum number of fields of a structure set or copied field by field instead of with a loop
#define FIELD_THRESHOLD 32

/// Maximum number of accesses of a mem* intrinsic expanded without a loop in pipelined code: longer ones stay a loop
#define NOLOOP_THRESHOLD 1024

#define DEBUG_TYPE "expand-mem-ops"

#if PANDA_LLVM_CLANG_MAJOR >= 5
#include "LowerMemIntrinsics.cpp"
#endif

static llvm::cl::opt<std::string>
    ExpandMemOpsOutdir("panda-expandmemops-outputdir",
                       llvm::cl::desc("Directory of the architecture.xml that tells the pipelined functions"),
                       llvm::cl::init(""));

static llvm::cl::opt<std::string>
    ExpandMemOpsPipelined("panda-expandmemops-pipelined",
                          llvm::cl::desc("Functions pipelined by --pipelining: name[=II],... or @ll for all"),
                          llvm::cl::init(""));

namespace llvm
{
   class expandMemOps : public ModulePass
#if PANDA_LLVM_CLANG_MAJOR >= 13
       ,
                        public PassInfoMixin<expandMemOps>
#endif
   {
    private:
      /**
       * Size in bytes of the scalars that make up the Len bytes starting at byte Offset of an array of objects of type
       * Ty, when those bytes are whole scalars of one size.
       * @param NoPointer cleared when one of the scalars is a pointer
       * @return the size of the scalars, or 0 when the bytes are not whole scalars of one size
       */
      uint64_t getUniformScalarSize(llvm::Type* Ty, uint64_t Offset, uint64_t Len, const llvm::DataLayout* DL,
                                    bool& NoPointer)
      {
         while(true)
         {
            // Ty is the element type of an array: find the element(s) the bytes belong to.
            if(!Ty->isSized())
            {
               return 0;
            }
            const auto ElSize = static_cast<uint64_t>(DL->getTypeAllocSize(Ty));
            if(ElSize == 0)
            {
               return 0;
            }
            Offset %= ElSize;
            if(Offset + Len > ElSize)
            {
               // The bytes span several elements: they are all of type Ty, so look at one of them, whole.
               if(Offset != 0 || Len % ElSize != 0)
               {
                  return 0;
               }
               Len = ElSize;
            }
            // Now the bytes lie within one element of type Ty.
            if(const auto AT = llvm::dyn_cast<llvm::ArrayType>(Ty))
            {
               Ty = AT->getElementType();
               continue;
            }
            if(const auto ST = llvm::dyn_cast<llvm::StructType>(Ty))
            {
               const auto SL = DL->getStructLayout(ST);
               const auto Idx = SL->getElementContainingOffset(Offset);
               const auto FieldOffset = static_cast<uint64_t>(SL->getElementOffset(Idx));
               const auto FieldType = ST->getElementType(Idx);
               if(FieldType->isSized() &&
                  Offset - FieldOffset + Len <= static_cast<uint64_t>(DL->getTypeAllocSize(FieldType)))
               {
                  // Within one field: treat it as an array of one element.
                  Offset -= FieldOffset;
                  Ty = FieldType;
                  continue;
               }
               // The bytes span several fields: only a whole structure whose fields are, without padding, scalars
               // of one size is accepted.
               if(Offset != 0 || Len != ElSize)
               {
                  return 0;
               }
               uint64_t Common = 0;
               uint64_t Next = 0;
               for(unsigned i = 0; i < ST->getNumElements(); ++i)
               {
                  const auto FT = ST->getElementType(i);
                  if(!FT->isSized() || static_cast<uint64_t>(SL->getElementOffset(i)) != Next)
                  {
                     return 0;
                  }
                  const auto FS = static_cast<uint64_t>(DL->getTypeAllocSize(FT));
                  if(FS == 0)
                  {
                     continue;
                  }
                  const auto S = getUniformScalarSize(FT, 0, FS, DL, NoPointer);
                  if(S == 0 || (Common != 0 && S != Common))
                  {
                     return 0;
                  }
                  Common = S;
                  Next += FS;
               }
               return Next == ElSize ? Common : 0;
            }
            if(Ty->isIntegerTy() || Ty->isFloatingPointTy() || Ty->isPointerTy())
            {
               if(Offset != 0 || Len != ElSize || static_cast<uint64_t>(DL->getTypeStoreSize(Ty)) != ElSize)
               {
                  return 0;
               }
               NoPointer &= !Ty->isPointerTy();
               return ElSize;
            }
            return 0;
         }
      }

      /**
       * Size in bytes of the elements of the object addressed by Addr that the Len bytes starting at Addr are made
       * of. The type of the object comes from the alloca or the global variable Addr points into, or from the GEP that
       * computes Addr, so that it does not depend on the pointer types (opaque since LLVM 15).
       * @param NoPointer cleared when one of the elements is a pointer
       * @return the size of the elements, or 0 when the bytes are not whole elements of one size or the type of the
       * object is not known
       */
      uint64_t getAccessedElementSize(llvm::Value* Addr, uint64_t Len, const llvm::DataLayout* DL, bool& NoPointer)
      {
         uint64_t Offset = 0;
         const auto Ty = getAccessedObjectType(Addr, DL, Offset);
         if(Len == 0 || !Ty)
         {
            return 0;
         }
         return getUniformScalarSize(Ty, Offset, Len, DL, NoPointer);
      }

      /**
       * Type of the object addressed by Addr: the type of the alloca or of the global variable Addr points into
       * (through constant offsets), or the type the GEP computing Addr points to, so that it does not depend on the
       * pointer types (opaque since LLVM 15). Addr points to byte Offset of an array of objects of that type.
       * @return the type, or nullptr when it is not known (a GEP on bytes does not tell it)
       */
      llvm::Type* getAccessedObjectType(llvm::Value* Addr, const llvm::DataLayout* DL, uint64_t& Offset)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 8
         llvm::APInt APOffset(DL->getIndexTypeSizeInBits(Addr->getType()), 0);
#else
         llvm::APInt APOffset(DL->getPointerTypeSizeInBits(Addr->getType()), 0);
#endif
         const auto Base = Addr->stripAndAccumulateInBoundsConstantOffsets(*DL, APOffset);
         llvm::Type* Ty = nullptr;
         if(const auto AI = llvm::dyn_cast<llvm::AllocaInst>(Base))
         {
            Ty = AI->getAllocatedType();
         }
         else if(const auto GV = llvm::dyn_cast<llvm::GlobalVariable>(Base))
         {
            Ty = GV->getValueType();
         }
         else if(const auto GEP = llvm::dyn_cast<llvm::GEPOperator>(Base))
         {
            // A byte GEP says nothing about the object
            if(!GEP->getResultElementType()->isIntegerTy(8))
            {
               Ty = GEP->getResultElementType();
            }
         }
         if(!Ty || APOffset.isNegative() || APOffset.getActiveBits() > 64)
         {
            return nullptr;
         }
         Offset = APOffset.getZExtValue();
         return Ty;
      }

      /// A scalar of Size bytes at byte Offset, set or copied by one store: a pointer of type Ty, or an integer of
      /// Size bytes when Ty is nullptr. Two pieces are equal when they have the same offset and size.
      struct MemPiece
      {
         uint64_t Offset;
         uint64_t Size;
         llvm::Type* Ty;
         bool operator==(const MemPiece& other) const
         {
            return Offset == other.Offset && Size == other.Size;
         }
      };

      /// What the bytes set or copied by a memory intrinsic are
      enum class AccessedLayout
      {
         Unknown, ///< the type of the object is not known
         Array,   ///< several elements of an array
         Record   ///< within one structure or one scalar: Pieces are its scalars and padding bytes
      };

      /**
       * Appends to Pieces the scalars of the object of type Ty at byte Base that hold its bytes [Begin, Begin + Count),
       * each padding byte as a piece of its own.
       * @return false when they are more than FIELD_THRESHOLD, or one of them is not an integer, a floating point value
       * or a pointer of 1, 2, 4 or 8 bytes accessed whole
       */
      bool appendScalarPieces(llvm::Type* Ty, uint64_t Base, uint64_t Begin, uint64_t Count, const llvm::DataLayout* DL,
                              llvm::SmallVectorImpl<MemPiece>& Pieces)
      {
         if(Count == 0)
         {
            return true;
         }
         if(!Ty->isSized() || Pieces.size() >= FIELD_THRESHOLD)
         {
            return false;
         }
         if(const auto AT = llvm::dyn_cast<llvm::ArrayType>(Ty))
         {
            const auto ET = AT->getElementType();
            if(!ET->isSized())
            {
               return false;
            }
            const auto ES = static_cast<uint64_t>(DL->getTypeAllocSize(ET));
            if(ES == 0)
            {
               return false;
            }
            for(auto Pos = Begin; Pos < Begin + Count;)
            {
               const auto Element = Pos / ES;
               const auto To = std::min(Begin + Count, (Element + 1) * ES);
               if(!appendScalarPieces(ET, Base + Element * ES, Pos - Element * ES, To - Pos, DL, Pieces))
               {
                  return false;
               }
               Pos = To;
            }
            return true;
         }
         if(const auto ST = llvm::dyn_cast<llvm::StructType>(Ty))
         {
            const auto SL = DL->getStructLayout(ST);
            const auto End = Begin + Count;
            auto Pos = Begin;
            for(unsigned i = 0; i < ST->getNumElements() && Pos < End; ++i)
            {
               const auto FT = ST->getElementType(i);
               if(!FT->isSized())
               {
                  return false;
               }
               const auto FieldBegin = static_cast<uint64_t>(SL->getElementOffset(i));
               const auto FieldEnd = FieldBegin + static_cast<uint64_t>(DL->getTypeAllocSize(FT));
               if(FieldEnd <= Pos || FieldBegin == FieldEnd)
               {
                  continue;
               }
               for(; Pos < std::min(FieldBegin, End); ++Pos)
               {
                  Pieces.push_back({Base + Pos, 1, nullptr});
               }
               const auto To = std::min(End, FieldEnd);
               if(Pos < To && !appendScalarPieces(FT, Base + FieldBegin, Pos - FieldBegin, To - Pos, DL, Pieces))
               {
                  return false;
               }
               Pos = std::max(Pos, To);
            }
            for(; Pos < End; ++Pos)
            {
               Pieces.push_back({Base + Pos, 1, nullptr});
            }
            return Pieces.size() <= FIELD_THRESHOLD;
         }
         if(Ty->isIntegerTy() || Ty->isFloatingPointTy() || Ty->isPointerTy())
         {
            const auto Size = static_cast<uint64_t>(DL->getTypeStoreSize(Ty));
            if(Begin != 0 || Count != Size || Size > 8 || !llvm::isPowerOf2_64(Size) ||
               static_cast<uint64_t>(DL->getTypeAllocSize(Ty)) != Size)
            {
               return false;
            }
            Pieces.push_back({Base, Size, Ty->isPointerTy() ? Ty : nullptr});
            return Pieces.size() <= FIELD_THRESHOLD;
         }
         return false;
      }

      /// Whether Addr points into a local or a global object, through GEPs and casts
      static bool pointsIntoLocalOrGlobal(llvm::Value* Addr)
      {
         auto V = Addr->stripPointerCasts();
         while(const auto GEP = llvm::dyn_cast<llvm::GEPOperator>(V))
         {
            V = GEP->getPointerOperand()->stripPointerCasts();
         }
         return llvm::isa<llvm::AllocaInst>(V) || llvm::isa<llvm::GlobalVariable>(V);
      }

      /**
       * Tells whether the Len bytes starting at Addr are several elements of an array, or lie within one structure or
       * one scalar; in the latter case, Pieces gets the scalars and padding bytes that make them up, at their offset
       * from Addr, when they are not more than FIELD_THRESHOLD (otherwise it is left empty). The layout of an object
       * that is not local or global is Unknown: reached through a pointer argument, it may be an interface, which
       * takes accesses of one size.
       */
      AccessedLayout getAccessedLayout(llvm::Value* Addr, uint64_t Len, const llvm::DataLayout* DL,
                                       llvm::SmallVectorImpl<MemPiece>& Pieces)
      {
         Pieces.clear();
         uint64_t Offset = 0;
         auto Ty = getAccessedObjectType(Addr, DL, Offset);
         if(!Ty || Len == 0 || !pointsIntoLocalOrGlobal(Addr))
         {
            return AccessedLayout::Unknown;
         }
         // Ty is the element type of an array: descend to the innermost structure or scalar holding all the bytes
         while(true)
         {
            if(!Ty->isSized())
            {
               return AccessedLayout::Unknown;
            }
            const auto ElSize = static_cast<uint64_t>(DL->getTypeAllocSize(Ty));
            if(ElSize == 0)
            {
               return AccessedLayout::Unknown;
            }
            Offset %= ElSize;
            if(Offset + Len > ElSize)
            {
               return AccessedLayout::Array;
            }
            if(const auto AT = llvm::dyn_cast<llvm::ArrayType>(Ty))
            {
               Ty = AT->getElementType();
               continue;
            }
            if(const auto ST = llvm::dyn_cast<llvm::StructType>(Ty))
            {
               const auto SL = DL->getStructLayout(ST);
               const auto Idx = SL->getElementContainingOffset(Offset);
               const auto FieldOffset = static_cast<uint64_t>(SL->getElementOffset(Idx));
               const auto FieldType = ST->getElementType(Idx);
               if(FieldType->isSized() &&
                  Offset - FieldOffset + Len <= static_cast<uint64_t>(DL->getTypeAllocSize(FieldType)))
               {
                  Offset -= FieldOffset;
                  Ty = FieldType;
                  continue;
               }
            }
            break;
         }
         if(!appendScalarPieces(Ty, 0, Offset, Len, DL, Pieces))
         {
            Pieces.clear();
            return AccessedLayout::Record;
         }
         for(auto& P : Pieces)
         {
            P.Offset -= Offset;
         }
         return AccessedLayout::Record;
      }

      /// Whether loop L or one of the loops containing it is pipelined (#pragma HLS pipeline in a loop body)
      static bool isInPipelinedLoop(const llvm::Loop* L)
      {
         for(; L; L = L->getParentLoop())
         {
            if(const auto ID = L->getLoopID())
            {
               for(unsigned i = 1; i < ID->getNumOperands(); ++i)
               {
                  const auto Entry = llvm::dyn_cast<llvm::MDNode>(ID->getOperand(i));
                  const auto Name =
                      Entry && Entry->getNumOperands() ? llvm::dyn_cast<llvm::MDString>(Entry->getOperand(0)) : nullptr;
                  if(Name && Name->getString() == "bambu.pipeline")
                  {
                     return true;
                  }
               }
            }
         }
         return false;
      }

      /// The functions pipelined as a whole: by #pragma HLS pipeline at function scope (architecture.xml) or by
      /// --pipelining. Options has only the names of --pipelining. AllPipelined is set by --pipelining=@ll.
      void readPipelinedFunctions(std::set<std::string>& Names, std::set<std::string>& Options, bool& AllPipelined)
      {
         AllPipelined = false;
         if(!ExpandMemOpsOutdir.empty())
         {
            pugi::xml_document doc;
            if(doc.load_file((ExpandMemOpsOutdir + "/architecture.xml").c_str()))
            {
               for(const auto& f : doc.child("module").children("function"))
               {
                  const auto style = f.attribute("pipeline_style");
                  if(style && std::string(style.value()) != "off")
                  {
                     Names.insert(f.attribute("symbol").value());
                  }
               }
            }
         }
         const std::string List = ExpandMemOpsPipelined;
         if(List == "@ll")
         {
            AllPipelined = true;
            return;
         }
         if(List == "no-@ll")
         {
            return;
         }
         for(size_t Begin = 0; Begin < List.size();)
         {
            auto End = List.find(',', Begin);
            End = End == std::string::npos ? List.size() : End;
            const auto Item = List.substr(Begin, End - Begin);
            const auto Name = Item.substr(0, Item.find('='));
            if(!Name.empty())
            {
               Names.insert(Name);
               Options.insert(Name);
            }
            Begin = End + 1;
         }
      }

      /// Whether F is pipelined as a whole, as FunctionBehavior of bambu decides it: its name is looked up as it is and
      /// demangled without the parameters, and a name given by --pipelining is also a prefix of the functions whose
      /// name starts with __float
      static bool isPipelinedFunction(const llvm::Function& F, const std::set<std::string>& Names,
                                      const std::set<std::string>& Options, bool AllPipelined)
      {
         if(AllPipelined)
         {
            return true;
         }
         const auto Name = F.getName().str();
         if(Names.count(Name))
         {
            return true;
         }
         if(Name.find("__float") == 0 && std::any_of(Options.begin(), Options.end(),
                                                     [&](const std::string& Option) { return Name.find(Option) == 0; }))
         {
            return true;
         }
         int status = 0;
         char* demangled = abi::__cxa_demangle(Name.c_str(), nullptr, nullptr, &status);
         if(!demangled)
         {
            return false;
         }
         std::string Plain(demangled);
         std::free(demangled);
         return status == 0 && Names.count(Plain.substr(0, Plain.find('(')));
      }

      /**
       * Gives a mem* intrinsic a length as wide as the index of its pointers. The expansions compute the addresses with
       * indices of the type of the length, which is unsigned, while a GEP extends its indices with the sign: with a
       * length of type i8 the byte 128 would be the byte -128.
       * @return the intrinsic, or the one that replaces it
       */
      static llvm::MemIntrinsic* widenLength(llvm::MemIntrinsic* MI, const llvm::DataLayout* DL)
      {
         const auto getIndexBits = [&](const llvm::Value* Addr) -> unsigned {
#if PANDA_LLVM_CLANG_MAJOR >= 8
            return DL->getIndexTypeSizeInBits(Addr->getType());
#else
            return DL->getPointerTypeSizeInBits(Addr->getType());
#endif
         };
         auto IndexBits = getIndexBits(MI->getRawDest());
         llvm::SmallVector<llvm::Type*, 3> Types;
         Types.push_back(MI->getRawDest()->getType());
         if(const auto Transfer = llvm::dyn_cast<llvm::MemTransferInst>(MI))
         {
            IndexBits = std::max(IndexBits, getIndexBits(Transfer->getRawSource()));
            Types.push_back(Transfer->getRawSource()->getType());
         }
         const auto Length = MI->getLength();
         if(Length->getType()->getIntegerBitWidth() >= IndexBits)
         {
            return MI;
         }
         llvm::IRBuilder<> Builder(MI);
         const auto IndexTy = Builder.getIntNTy(IndexBits);
         Types.push_back(IndexTy);
         llvm::SmallVector<llvm::Value*, 5> Args(MI->arg_begin(), MI->arg_end());
         // the length is the third argument of all of them
         Args[2] = Builder.CreateZExt(Length, IndexTy);
         const auto Wide =
             Builder.CreateCall(llvm::Intrinsic::getDeclaration(MI->getModule(), MI->getIntrinsicID(), Types), Args);
         Wide->setAttributes(MI->getAttributes());
         Wide->copyMetadata(*MI);
         MI->eraseFromParent();
         return llvm::cast<llvm::MemIntrinsic>(Wide);
      }

      /// Alignment of the destination of a memory intrinsic.
      unsigned getDestAlignLocal(llvm::MemIntrinsic* MI, const llvm::DataLayout* DL)
      {
#if PANDA_LLVM_CLANG_MAJOR <= 6
         return std::max(MI->getAlignment(), 1U);
#elif PANDA_LLVM_CLANG_MAJOR < 16
         return std::max(MI->getDestAlignment(), 1U);
#else
         return static_cast<unsigned>(
             std::max(MI->getDestAlign().valueOrOne().value(), MI->getRawDest()->getPointerAlignment(*DL).value()));
#endif
      }

      /// Alignment of the source of a memory transfer intrinsic.
      unsigned getSourceAlignLocal(llvm::MemTransferInst* MI, const llvm::DataLayout* DL)
      {
#if PANDA_LLVM_CLANG_MAJOR <= 6
         return std::max(MI->getAlignment(), 1U);
#elif PANDA_LLVM_CLANG_MAJOR < 16
         return std::max(MI->getSourceAlignment(), 1U);
#else
         return static_cast<unsigned>(
             std::max(MI->getSourceAlign().valueOrOne().value(), MI->getRawSource()->getPointerAlignment(*DL).value()));
#endif
      }

      unsigned getLoopOperandSizeInBytesLocal(llvm::Type* Type)
      {
         if(auto* VTy = dyn_cast<llvm::VectorType>(Type))
         {
#if PANDA_LLVM_CLANG_MAJOR >= 12
            return (VTy->getElementCount().getFixedValue() * VTy->getElementType()->getPrimitiveSizeInBits()) / 8;
#else
            return (VTy->getNumElements() * VTy->getElementType()->getPrimitiveSizeInBits()) / 8;
#endif
         }
         return Type->getPrimitiveSizeInBits() / 8;
      }

      llvm::Type* getMemcpyLoopLoweringTypeLocal(llvm::LLVMContext& Context, llvm::ConstantInt* Length,
                                                 unsigned src_align, unsigned dst_align, llvm::Value* src_addr,
                                                 llvm::Value* dst_addr, const llvm::DataLayout* DL, bool is_volatile,
                                                 bool& Optimize)
      {
         if(!is_volatile)
         {
            // Copy element by element when both sides are arrays of integers or floating point values of the same
            // size, so that the copy accesses them with the same data size as the rest of the code does. The elements
            // are copied as integers of their size. Arrays of pointers are copied byte by byte, as before.
            const auto Len = Length->getZExtValue();
            auto SrcNoPointer = true;
            auto DstNoPointer = true;
            const auto SrcElSize = getAccessedElementSize(src_addr, Len, DL, SrcNoPointer);
            const auto DstElSize = getAccessedElementSize(dst_addr, Len, DL, DstNoPointer);
            if(SrcNoPointer && DstNoPointer && SrcElSize != 0 && SrcElSize == DstElSize && SrcElSize <= 8 &&
               llvm::isPowerOf2_64(SrcElSize) && SrcElSize <= src_align && DstElSize <= dst_align)
            {
               Optimize = true;
               LLVM_DEBUG(llvm::dbgs() << "memcpy can be optimized\n");
               LLVM_DEBUG(llvm::dbgs() << "Element size=" << SrcElSize << "\n");
               return llvm::Type::getIntNTy(Context, static_cast<unsigned>(SrcElSize * 8));
            }
            // One side is an array of integers or floating point values and the type of the other one is not known (a
            // pointer argument, for example): the copy uses the element size of the array, if the alignment of both
            // sides allows it.
            uint64_t Offset = 0;
            const auto SrcKnown = getAccessedObjectType(src_addr, DL, Offset) != nullptr;
            const auto DstKnown = getAccessedObjectType(dst_addr, DL, Offset) != nullptr;
            const auto ElSize = SrcKnown ? SrcElSize : DstElSize;
            if(SrcKnown != DstKnown && (SrcKnown ? SrcNoPointer : DstNoPointer) && ElSize != 0 && ElSize <= 8 &&
               llvm::isPowerOf2_64(ElSize) && ElSize <= src_align && ElSize <= dst_align)
            {
               Optimize = true;
               LLVM_DEBUG(llvm::dbgs() << "memcpy can be optimized\n");
               LLVM_DEBUG(llvm::dbgs() << "Element size=" << ElSize << "\n");
               return llvm::Type::getIntNTy(Context, static_cast<unsigned>(ElSize * 8));
            }
            if(src_align == dst_align && dst_align == Len && dst_align <= 8)
            {
               LLVM_DEBUG(llvm::dbgs() << "memcpy can be optimized\n");
               LLVM_DEBUG(llvm::dbgs() << "Align=" << src_align << "\n");
               return llvm::Type::getIntNTy(Context, src_align * 8);
            }
         }
         return llvm::Type::getInt8Ty(Context);
      }

      void getMemcpyLoopResidualLoweringTypeLocal(llvm::SmallVectorImpl<llvm::Type*>& OpsOut,
                                                  llvm::LLVMContext& Context, unsigned RemainingBytes,
                                                  unsigned SrcAlign, unsigned DestAlign)
      {
         for(unsigned i = 0; i != RemainingBytes; ++i)
         {
            OpsOut.push_back(llvm::Type::getInt8Ty(Context));
         }
      }

      /**
       * Expands a memcpy of a constant length. The bytes within one structure are copied field by field, without a
       * loop, or byte by byte when the other side does not allow it. Arrays are copied element by element, when both
       * sides are arrays of integers or floating point values of the same size; the copy from a whole local or global
       * object is peeled when it has few elements, otherwise it is a loop. With NoLoop (the memcpy is in a pipelined
       * function or loop, where every loop must be unrolled) it is peeled when it has at most NOLOOP_THRESHOLD
       * elements. InLoop tells whether the memcpy is in a loop.
       */
      void createMemCpyLoopKnownSizeLocal(llvm::Instruction* InsertBefore, llvm::Value* src_addr, llvm::Value* dst_addr,
                                          llvm::ConstantInt* CopyLen, unsigned src_align, unsigned dst_align,
                                          bool src_volatile, bool dst_volatile, const llvm::DataLayout* DL, bool NoLoop,
                                          bool InLoop)
      {
         LLVM_DEBUG(llvm::dbgs() << "src: align: " << src_align << ", volatile: " << src_volatile << "\n");
         LLVM_DEBUG(llvm::dbgs() << "dst: align: " << dst_align << ", volatile: " << dst_volatile << "\n");
         // No need to expand zero length copies.
         if(CopyLen->isZero())
         {
            return;
         }

         bool CopyBytes = false;
         if(!src_volatile && !dst_volatile && CopyLen->getValue().getActiveBits() <= 64)
         {
            const auto Len = CopyLen->getZExtValue();
            llvm::SmallVector<MemPiece, 16> SrcPieces;
            llvm::SmallVector<MemPiece, 16> DstPieces;
            const auto SrcLayout = getAccessedLayout(src_addr, Len, DL, SrcPieces);
            const auto DstLayout = getAccessedLayout(dst_addr, Len, DL, DstPieces);
            const llvm::SmallVectorImpl<MemPiece>* Pieces = nullptr;
            if(SrcLayout == AccessedLayout::Record && !SrcPieces.empty() &&
               (DstLayout == AccessedLayout::Unknown ||
                (DstLayout == AccessedLayout::Record && DstPieces == SrcPieces)))
            {
               Pieces = &SrcPieces;
            }
            else if(DstLayout == AccessedLayout::Record && !DstPieces.empty() && SrcLayout == AccessedLayout::Unknown)
            {
               Pieces = &DstPieces;
            }
            // The side of unknown type may be an interface, which takes aligned accesses of one size: fields of
            // different sizes, or larger than the alignment of that side, are copied byte by byte.
            if(Pieces && ((SrcLayout == AccessedLayout::Unknown && !canAccessUnknown(*Pieces, src_align)) ||
                          (DstLayout == AccessedLayout::Unknown && !canAccessUnknown(*Pieces, dst_align))))
            {
               Pieces = nullptr;
               CopyBytes = true;
            }
            if(Pieces)
            {
               LLVM_DEBUG(llvm::dbgs() << "memcpy copied field by field: " << Pieces->size() << " fields\n");
               llvm::IRBuilder<> Builder(InsertBefore);
               const auto SameSize = haveSameSize(*Pieces);
               const auto TypeOfLen = CopyLen->getType();
               for(size_t i = 0; i < Pieces->size(); ++i)
               {
                  const auto& P = (*Pieces)[i];
                  // A pointer field is copied as a pointer, unless the other side has an integer there
                  auto Ty = P.Ty;
                  if(Ty && SrcLayout == AccessedLayout::Record && DstLayout == AccessedLayout::Record &&
                     (SrcPieces[i].Ty != Ty || DstPieces[i].Ty != Ty))
                  {
                     Ty = nullptr;
                  }
                  if(!Ty)
                  {
                     Ty = Builder.getIntNTy(static_cast<unsigned>(P.Size * 8));
                  }
                  const auto Load = createAlignedLoadLocal(
                      Builder, Ty, getPieceAddress(Builder, src_addr, P, Ty, SameSize, TypeOfLen),
                      static_cast<unsigned>(llvm::MinAlign(src_align, P.Offset)), false);
                  createAlignedStoreLocal(Builder, Load, getPieceAddress(Builder, dst_addr, P, Ty, SameSize, TypeOfLen),
                                          static_cast<unsigned>(llvm::MinAlign(dst_align, P.Offset)), false);
               }
               return;
            }
         }

         llvm::BasicBlock* PreLoopBB = InsertBefore->getParent();
         llvm::BasicBlock* PostLoopBB = nullptr;
         llvm::Function* ParentFunc = PreLoopBB->getParent();
         llvm::LLVMContext& Ctx = PreLoopBB->getContext();

         bool PeelCandidate = false;
         const auto TypeOfCopyLen = CopyLen->getType();
         const auto LoopOpType =
             CopyBytes ? static_cast<llvm::Type*>(llvm::Type::getInt8Ty(Ctx)) :
                         getMemcpyLoopLoweringTypeLocal(Ctx, CopyLen, src_align, dst_align, src_addr, dst_addr, DL,
                                                        src_volatile || dst_volatile, PeelCandidate);

         const auto LoopOpSize = getLoopOperandSizeInBytesLocal(LoopOpType);
         const auto LoopEndCount = CopyLen->getZExtValue() / LoopOpSize;

         const auto SrcAS = cast<llvm::PointerType>(src_addr->getType())->getAddressSpace();
         const auto DstAS = cast<llvm::PointerType>(dst_addr->getType())->getAddressSpace();

         auto BytesCopied = LoopEndCount * LoopOpSize;
         const auto RemainingBytes = CopyLen->getZExtValue() - BytesCopied;

         LLVM_DEBUG(llvm::dbgs() << "  size: " << LoopOpSize << ", count: " << LoopEndCount
                                 << ", left: " << RemainingBytes << "\n");

         bool do_unrolling;
#if PANDA_LLVM_CLANG_MAJOR == 7
         do_unrolling = false;
#else
         do_unrolling = true;
#endif
         // Peel the copy from a whole local or global object into a non-global destination, only when it has few
         // elements: longer copies stay a loop, also from a constant global. The copy of a constant global into a
         // whole local object that is only read afterwards is peeled whatever its length, unless it is in a loop:
         // bambu turns these stores of constants into the initialization of the memory.
         const auto src_base = src_addr->stripPointerCasts();
         const auto dst_base = dst_addr->stripPointerCasts();
         const auto srcIsAlloca = llvm::isa<llvm::AllocaInst>(src_base);
         const auto srcGlobal = llvm::isa<llvm::GlobalVariable>(src_base);
         llvm::SmallPtrSet<const llvm::Value*, 16> Visited;
         const auto fromConstant = srcGlobal && llvm::cast<llvm::GlobalVariable>(src_base)->isConstant();
         do_unrolling &= LoopEndCount <= PEEL_THRESHOLD ||
                         (fromConstant && !InLoop && isWholeLocalObject(dst_base, CopyLen->getZExtValue(), DL) &&
                          isOnlyRead(dst_base, InsertBefore, Visited));

         // At least the alignment of the type, but the one of the object when it is greater: with -m32 a 64-bit integer
         // is aligned to 4, also in an array aligned to 8
#if PANDA_LLVM_CLANG_MAJOR < 12
         const auto OpAlign = static_cast<unsigned>(DL->getABITypeAlignment(LoopOpType));
#else
         const auto OpAlign = static_cast<unsigned>(DL->getABITypeAlign(LoopOpType).value());
#endif
         const auto SrcOpAlign = std::max(OpAlign, static_cast<unsigned>(llvm::MinAlign(src_align, LoopOpSize)));
         const auto DstOpAlign = std::max(OpAlign, static_cast<unsigned>(llvm::MinAlign(dst_align, LoopOpSize)));
         // One element needs no loop
         if(LoopEndCount == 1 || (NoLoop && LoopEndCount <= NOLOOP_THRESHOLD) ||
            (do_unrolling && !src_volatile && !dst_volatile && (srcIsAlloca || srcGlobal) &&
             !llvm::isa<llvm::Constant>(dst_base) && PeelCandidate))
         {
            llvm::PointerType* SrcOpType = llvm::PointerType::get(LoopOpType, SrcAS);
            llvm::PointerType* DstOpType = llvm::PointerType::get(LoopOpType, DstAS);
            llvm::IRBuilder<> Builder(InsertBefore);
            auto srcAddress = Builder.CreateBitCast(src_addr, SrcOpType);
            auto dstAddress = Builder.CreateBitCast(dst_addr, DstOpType);
            for(auto LI = 0u; LI < LoopEndCount; ++LI)
            {
               auto* SrcGEP =
                   Builder.CreateInBoundsGEP(LoopOpType, srcAddress, llvm::ConstantInt::get(TypeOfCopyLen, LI));
               auto* Load = createAlignedLoadLocal(Builder, LoopOpType, SrcGEP, SrcOpAlign, src_volatile);
               auto* DstGEP =
                   Builder.CreateInBoundsGEP(LoopOpType, dstAddress, llvm::ConstantInt::get(TypeOfCopyLen, LI));
               createAlignedStoreLocal(Builder, Load, DstGEP, DstOpAlign, dst_volatile);
            }
         }
         else if(LoopEndCount != 0)
         {
            // Split
            PostLoopBB = PreLoopBB->splitBasicBlock(InsertBefore, "memcpy-split");
            llvm::BasicBlock* LoopBB = llvm::BasicBlock::Create(Ctx, "load-store-loop", ParentFunc, PostLoopBB);
            PreLoopBB->getTerminator()->setSuccessor(0, LoopBB);

            llvm::IRBuilder<> PLBuilder(PreLoopBB->getTerminator());

            // Cast the Src and Dst pointers to pointers to the loop operand type (if
            // needed).
            llvm::PointerType* SrcOpType = llvm::PointerType::get(LoopOpType, SrcAS);
            llvm::PointerType* DstOpType = llvm::PointerType::get(LoopOpType, DstAS);
            if(src_addr->getType() != SrcOpType)
            {
               src_addr = PLBuilder.CreateBitCast(src_addr, SrcOpType);
            }
            if(dst_addr->getType() != DstOpType)
            {
               dst_addr = PLBuilder.CreateBitCast(dst_addr, DstOpType);
            }

            llvm::IRBuilder<> LoopBuilder(LoopBB);
            llvm::PHINode* LoopIndex = LoopBuilder.CreatePHI(TypeOfCopyLen, 2, "loop-index");
            LoopIndex->addIncoming(llvm::ConstantInt::get(TypeOfCopyLen, 0U), PreLoopBB);
            // Loop Body
            auto* SrcGEP = LoopBuilder.CreateInBoundsGEP(LoopOpType, src_addr, LoopIndex);
            auto* Load = createAlignedLoadLocal(LoopBuilder, LoopOpType, SrcGEP, SrcOpAlign, src_volatile);
            auto* DstGEP = LoopBuilder.CreateInBoundsGEP(LoopOpType, dst_addr, LoopIndex);
            auto* Store = createAlignedStoreLocal(LoopBuilder, Load, DstGEP, DstOpAlign, dst_volatile);
            llvm::MDNode* Copy = nullptr;
            if(!src_volatile && !dst_volatile)
            {
               // The two sides of a memcpy are either disjoint or the same object, so an element never depends on the
               // ones before it. This is not what alias.scope and noalias say: they would exclude the same object,
               // and LLVM may then remove a store that is needed. Only the serializer of the bambu IR reads this. The
               // branch has the mark too: it is there only as long as this loop is.
               Copy = llvm::MDNode::getDistinct(Ctx, llvm::ArrayRef<llvm::Metadata*>());
               Load->setMetadata(MEMCPY_LOOP_METADATA, Copy);
               Store->setMetadata(MEMCPY_LOOP_METADATA, Copy);
            }

            auto* NewIndex = LoopBuilder.CreateAdd(LoopIndex, llvm::ConstantInt::get(TypeOfCopyLen, 1U));
            LoopIndex->addIncoming(NewIndex, LoopBB);

            // Create the loop branch condition.
            llvm::Constant* LoopEndCI = llvm::ConstantInt::get(TypeOfCopyLen, LoopEndCount);
            auto* Branch = LoopBuilder.CreateCondBr(LoopBuilder.CreateICmpULT(NewIndex, LoopEndCI), LoopBB, PostLoopBB);
            if(Copy)
            {
               Branch->setMetadata(MEMCPY_LOOP_METADATA, Copy);
            }
         }

         if(RemainingBytes)
         {
            llvm::IRBuilder<> RBuilder(PostLoopBB ? PostLoopBB->getFirstNonPHI() : InsertBefore);

            // Update the alignment based on the copy size used in the loop body.
            src_align = std::min(src_align, LoopOpSize);
            dst_align = std::min(dst_align, LoopOpSize);

            llvm::SmallVector<llvm::Type*, 5> RemainingOps;
            getMemcpyLoopResidualLoweringTypeLocal(RemainingOps, Ctx, RemainingBytes, src_align, dst_align);

            for(auto OpTy : RemainingOps)
            {
               // Calculate the new index
               unsigned OperandSize = getLoopOperandSizeInBytesLocal(OpTy);
               uint64_t GepIndex = BytesCopied / OperandSize;
               assert(GepIndex * OperandSize == BytesCopied && "Division should have no Remainder!");
               // Cast source to operand type and load
               llvm::PointerType* SrcPtrType = llvm::PointerType::get(OpTy, SrcAS);
               llvm::Value* CastedSrc =
                   src_addr->getType() == SrcPtrType ? src_addr : RBuilder.CreateBitCast(src_addr, SrcPtrType);
               auto* SrcGEP =
                   RBuilder.CreateInBoundsGEP(OpTy, CastedSrc, llvm::ConstantInt::get(TypeOfCopyLen, GepIndex));
               auto* Load =
#if PANDA_LLVM_CLANG_MAJOR <= 11
                   RBuilder.CreateLoad(SrcGEP, src_volatile);
#else
                   RBuilder.CreateLoad(OpTy, SrcGEP, src_volatile);
#endif
               // Cast destination to operand type and store.
               auto* DstPtrType = llvm::PointerType::get(OpTy, DstAS);
               auto* CastedDst =
                   dst_addr->getType() == DstPtrType ? dst_addr : RBuilder.CreateBitCast(dst_addr, DstPtrType);
               auto* DstGEP =
                   RBuilder.CreateInBoundsGEP(OpTy, CastedDst, llvm::ConstantInt::get(TypeOfCopyLen, GepIndex));
               RBuilder.CreateStore(Load, DstGEP, dst_volatile);

               BytesCopied += OperandSize;
            }
         }
         assert(BytesCopied == CopyLen->getZExtValue() && "Bytes copied should match size in the call!");
      }

      static llvm::StoreInst* createAlignedStoreLocal(llvm::IRBuilder<>& B, llvm::Value* V, llvm::Value* Ptr,
                                                      unsigned Align, bool IsVolatile)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 11
         return B.CreateAlignedStore(V, Ptr, llvm::MaybeAlign(Align), IsVolatile);
#else
         return B.CreateAlignedStore(V, Ptr, Align, IsVolatile);
#endif
      }

      static llvm::LoadInst* createAlignedLoadLocal(llvm::IRBuilder<>& B, llvm::Type* Ty, llvm::Value* Ptr,
                                                    unsigned Align, bool IsVolatile)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 10
         return B.CreateAlignedLoad(Ty, Ptr, llvm::MaybeAlign(Align), IsVolatile);
#elif PANDA_LLVM_CLANG_MAJOR >= 8
         return B.CreateAlignedLoad(Ty, Ptr, Align, IsVolatile);
#else
         return B.CreateAlignedLoad(Ptr, Align, IsVolatile);
#endif
      }

      /// Address of the piece P of the bytes at Addr, as a pointer to Ty, the type of P.Size bytes it is accessed as.
      /// When all the pieces have the same size, it is an index on Ty, otherwise a byte offset.
      static llvm::Value* getPieceAddress(llvm::IRBuilder<>& B, llvm::Value* Addr, const MemPiece& P, llvm::Type* Ty,
                                          bool SameSize, llvm::Type* IndexTy)
      {
         const auto AS = llvm::cast<llvm::PointerType>(Addr->getType())->getAddressSpace();
         if(SameSize)
         {
            const auto Ptr = B.CreateBitCast(Addr, llvm::PointerType::get(Ty, AS));
            return B.CreateInBoundsGEP(Ty, Ptr, llvm::ConstantInt::get(IndexTy, P.Offset / P.Size));
         }
         const auto Int8Ty = B.getInt8Ty();
         const auto Ptr = B.CreateInBoundsGEP(Int8Ty, B.CreateBitCast(Addr, llvm::PointerType::get(Int8Ty, AS)),
                                              llvm::ConstantInt::get(IndexTy, P.Offset));
         return B.CreateBitCast(Ptr, llvm::PointerType::get(Ty, AS));
      }

      static bool haveSameSize(const llvm::SmallVectorImpl<MemPiece>& Pieces)
      {
         for(const auto& P : Pieces)
         {
            if(P.Size != Pieces.front().Size || P.Offset % P.Size != 0)
            {
               return false;
            }
         }
         return true;
      }

      /// Whether V is a local variable of Size bytes
      static bool isWholeLocalObject(const llvm::Value* V, uint64_t Size, const llvm::DataLayout* DL)
      {
         const auto AI = llvm::dyn_cast<llvm::AllocaInst>(V);
         return AI && !AI->isArrayAllocation() &&
                static_cast<uint64_t>(DL->getTypeAllocSize(AI->getAllocatedType())) == Size;
      }

      /// Whether the object at Addr is only read, also by the functions it is passed to, apart from the intrinsic Copy.
      /// A volatile read does not count: bambu keeps the writes before it.
      static bool isOnlyRead(const llvm::Value* Addr, const llvm::Instruction* Copy,
                             llvm::SmallPtrSetImpl<const llvm::Value*>& Visited)
      {
         if(!Visited.insert(Addr).second)
         {
            return true;
         }
         for(const auto U : Addr->users())
         {
            if(U == Copy)
            {
               continue;
            }
            if(const auto LI = llvm::dyn_cast<llvm::LoadInst>(U))
            {
               if(LI->isVolatile())
               {
                  return false;
               }
               continue;
            }
            if(llvm::isa<llvm::BitCastInst>(U) || llvm::isa<llvm::GetElementPtrInst>(U))
            {
               if(!isOnlyRead(U, Copy, Visited))
               {
                  return false;
               }
               continue;
            }
            if(const auto II = llvm::dyn_cast<llvm::IntrinsicInst>(U))
            {
               const auto MT = llvm::dyn_cast<llvm::MemTransferInst>(II);
               if(II->getIntrinsicID() == llvm::Intrinsic::lifetime_start ||
                  II->getIntrinsicID() == llvm::Intrinsic::lifetime_end || (MT && MT->getRawDest() != Addr))
               {
                  continue;
               }
               return false;
            }
            const auto CI = llvm::dyn_cast<llvm::CallInst>(U);
            const auto Callee = CI ? CI->getCalledFunction() : nullptr;
            if(!Callee || Callee->isDeclaration() || Callee->isVarArg())
            {
               return false;
            }
            for(const auto& Arg : Callee->args())
            {
               if(CI->getArgOperand(Arg.getArgNo()) == Addr && !isOnlyRead(&Arg, Copy, Visited))
               {
                  return false;
               }
            }
         }
         return true;
      }

      /// Whether an object of unknown type with the given alignment can be accessed by Pieces: they have one size, not
      /// larger than the alignment
      static bool canAccessUnknown(const llvm::SmallVectorImpl<MemPiece>& Pieces, unsigned Align)
      {
         return haveSameSize(Pieces) && Pieces.front().Size <= Align;
      }

      /// Pieces of Size bytes covering Len bytes
      static void getUniformPieces(uint64_t Len, uint64_t Size, llvm::SmallVectorImpl<MemPiece>& Pieces)
      {
         Pieces.clear();
         for(uint64_t Offset = 0; Offset + Size <= Len; Offset += Size)
         {
            Pieces.push_back({Offset, Size, nullptr});
         }
      }

      /// Size of the stores of a memset of Len bytes that is not set field by field
      uint64_t getMemsetStoreSize(llvm::MemSetInst* Memset, uint64_t Len, const llvm::DataLayout* DL)
      {
         // A volatile memset keeps writing bytes: the number and the size of its accesses do not change
         if(Memset->isVolatile() || !llvm::isa<llvm::ConstantInt>(Memset->getValue()))
         {
            return 1;
         }
         const auto dst_addr = Memset->getRawDest();
         const auto DstAlign = getDestAlignLocal(Memset, DL);
         auto NoPointer = true;
         auto StoreSize = getAccessedElementSize(dst_addr, Len, DL, NoPointer);
         if(StoreSize == 0 || StoreSize > 8 || !llvm::isPowerOf2_64(StoreSize))
         {
            StoreSize = std::min<uint64_t>(DstAlign, 8);
         }
         // An object that is not local or global may be an interface, which takes only aligned accesses
         if(!pointsIntoLocalOrGlobal(dst_addr))
         {
            StoreSize = std::min<uint64_t>(StoreSize, DstAlign);
         }
         while(StoreSize > 1 && Len % StoreSize != 0)
         {
            StoreSize /= 2;
         }
         return std::max<uint64_t>(StoreSize, 1);
      }

      /// Whether the expansion of a memory intrinsic has a loop also in pipelined code
      bool alwaysNeedsLoop(llvm::MemIntrinsic* MemCall, const llvm::DataLayout* DL)
      {
         const auto ConstLen = llvm::dyn_cast<llvm::ConstantInt>(MemCall->getLength());
         // no access is wider than 8 bytes
         if(!ConstLen || ConstLen->getValue().ugt(8 * NOLOOP_THRESHOLD))
         {
            return true;
         }
         const auto Len = ConstLen->getZExtValue();
         if(const auto Memset = llvm::dyn_cast<llvm::MemSetInst>(MemCall))
         {
            return Len / getMemsetStoreSize(Memset, Len, DL) > NOLOOP_THRESHOLD;
         }
         const auto Transfer = llvm::cast<llvm::MemTransferInst>(MemCall);
         const auto IsMove = llvm::isa<llvm::MemMoveInst>(MemCall);
         bool Optimize = false;
         const auto OpSize = getLoopOperandSizeInBytesLocal(getMemcpyLoopLoweringTypeLocal(
             MemCall->getContext(), ConstLen, getSourceAlignLocal(Transfer, DL), getDestAlignLocal(Transfer, DL),
             Transfer->getRawSource(), Transfer->getRawDest(), DL, Transfer->isVolatile(), Optimize));
         return (IsMove && Transfer->isVolatile()) || Len / OpSize + (IsMove ? Len % OpSize : 0) > NOLOOP_THRESHOLD;
      }

      /**
       * Expands a memset. A constant byte set over a constant length is stored with the size of the elements of the
       * destination, so that the destination keeps being accessed with one data size; when they are not known, with
       * the size its alignment allows. The length is a multiple of that size. A volatile memset writes bytes. The
       * bytes within one structure are set field by field, without a loop; with NoLoop (the memset is in a pipelined
       * function or loop, where every loop must be unrolled) so are the elements of an array, when they are at most
       * NOLOOP_THRESHOLD. Otherwise the stores are in a loop.
       */
      void expandMemSetAsLoopLocal(llvm::MemSetInst* Memset, const llvm::DataLayout* DL, bool NoLoop)
      {
         llvm::Instruction* InsertBefore = Memset;
         llvm::Value* dst_addr = Memset->getRawDest();
         llvm::Value* CopyLen = Memset->getLength();
         llvm::Value* SetValue = Memset->getValue();
         const auto DstAlign = getDestAlignLocal(Memset, DL);
         bool IsVolatile = Memset->isVolatile();
         llvm::Type* TypeOfCopyLen = CopyLen->getType();

         uint64_t StoreSize = 1;
         llvm::SmallVector<MemPiece, 16> Pieces;
         const auto ConstLen = llvm::dyn_cast<llvm::ConstantInt>(CopyLen);
         const auto ConstValue = llvm::dyn_cast<llvm::ConstantInt>(SetValue);
         if(ConstLen && ConstLen->getValue().getActiveBits() <= 64)
         {
            const auto Len = ConstLen->getZExtValue();
            if(ConstValue)
            {
               if(!IsVolatile && getAccessedLayout(dst_addr, Len, DL, Pieces) == AccessedLayout::Record &&
                  !Pieces.empty())
               {
                  LLVM_DEBUG(llvm::dbgs() << "memset set field by field\n");
               }
               else
               {
                  StoreSize = getMemsetStoreSize(Memset, Len, DL);
                  if(NoLoop && Len / StoreSize <= NOLOOP_THRESHOLD)
                  {
                     getUniformPieces(Len, StoreSize, Pieces);
                  }
                  else
                  {
                     Pieces.clear();
                  }
               }
            }
            else if(NoLoop && Len <= NOLOOP_THRESHOLD)
            {
               getUniformPieces(Len, 1, Pieces);
            }
         }

         if(!Pieces.empty())
         {
            LLVM_DEBUG(llvm::dbgs() << "memset expanded into " << Pieces.size() << " stores\n");
            llvm::IRBuilder<> Builder(InsertBefore);
            const auto SameSize = haveSameSize(Pieces);
            for(const auto& P : Pieces)
            {
               llvm::Value* V = SetValue;
               if(ConstValue)
               {
                  const auto Splat = llvm::APInt::getSplat(static_cast<unsigned>(P.Size * 8), ConstValue->getValue());
                  V = llvm::ConstantInt::get(Memset->getContext(), Splat);
                  // A pointer field is set as a pointer
                  if(P.Ty)
                  {
                     V = Splat.getBoolValue() ? llvm::ConstantExpr::getIntToPtr(llvm::cast<llvm::Constant>(V), P.Ty) :
                                                llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(P.Ty));
                  }
               }
               createAlignedStoreLocal(Builder, V,
                                       getPieceAddress(Builder, dst_addr, P, V->getType(), SameSize, TypeOfCopyLen),
                                       static_cast<unsigned>(llvm::MinAlign(DstAlign, P.Offset)), IsVolatile);
            }
            return;
         }

         llvm::BasicBlock* OrigBB = InsertBefore->getParent();
         llvm::Function* F = OrigBB->getParent();
         llvm::BasicBlock* NewBB = OrigBB->splitBasicBlock(InsertBefore, "split");
         llvm::BasicBlock* LoopBB = llvm::BasicBlock::Create(F->getContext(), "loadstoreloop", F, NewBB);

         const auto StoreAlign = static_cast<unsigned>(llvm::MinAlign(DstAlign, StoreSize));
         llvm::Value* ActualCopyLen = CopyLen;
         if(StoreSize > 1)
         {
            LLVM_DEBUG(llvm::dbgs() << "memset can be optimized\n");
            LLVM_DEBUG(llvm::dbgs() << "Store size=" << StoreSize << "\n");
            SetValue = llvm::ConstantInt::get(
                F->getContext(), llvm::APInt::getSplat(static_cast<unsigned>(StoreSize * 8), ConstValue->getValue()));
            ActualCopyLen = llvm::ConstantInt::get(TypeOfCopyLen, ConstLen->getZExtValue() / StoreSize);
         }
         else
         {
            LLVM_DEBUG(llvm::dbgs() << "memset cannot be optimized\n");
         }
         llvm::IRBuilder<> Builder(OrigBB->getTerminator());

         // Cast pointer to the type of value getting stored
         unsigned dstAS = cast<llvm::PointerType>(dst_addr->getType())->getAddressSpace();
         dst_addr = Builder.CreateBitCast(dst_addr, llvm::PointerType::get(SetValue->getType(), dstAS));

         Builder.CreateCondBr(Builder.CreateICmpEQ(llvm::ConstantInt::get(TypeOfCopyLen, 0), CopyLen), NewBB, LoopBB);
         OrigBB->getTerminator()->eraseFromParent();

         llvm::IRBuilder<> LoopBuilder(LoopBB);
         llvm::PHINode* LoopIndex = LoopBuilder.CreatePHI(TypeOfCopyLen, 0);
         LoopIndex->addIncoming(llvm::ConstantInt::get(TypeOfCopyLen, 0), OrigBB);

         if(StoreSize > 1)
         {
            createAlignedStoreLocal(LoopBuilder, SetValue,
                                    LoopBuilder.CreateInBoundsGEP(SetValue->getType(), dst_addr, LoopIndex), StoreAlign,
                                    IsVolatile);
         }
         else
         {
            LoopBuilder.CreateStore(SetValue, LoopBuilder.CreateInBoundsGEP(SetValue->getType(), dst_addr, LoopIndex),
                                    IsVolatile);
         }

         llvm::Value* NewIndex = LoopBuilder.CreateAdd(LoopIndex, llvm::ConstantInt::get(TypeOfCopyLen, 1));
         LoopIndex->addIncoming(NewIndex, LoopBB);

         LoopBuilder.CreateCondBr(LoopBuilder.CreateICmpULT(NewIndex, ActualCopyLen), LoopBB, NewBB);
      }

      /**
       * Expands a memmove of a constant length without a loop, for pipelined code: all the elements are loaded before
       * any of them is stored, so that the source and the destination may overlap. They are accessed with the size
       * a memcpy between them would use.
       * @return false, and nothing is changed, when the memmove is volatile or has more than NOLOOP_THRESHOLD elements
       */
      bool expandMemMoveWithoutLoopLocal(llvm::MemMoveInst* Memmove, llvm::ConstantInt* CopyLen,
                                         const llvm::DataLayout* DL)
      {
         if(Memmove->isVolatile() || CopyLen->getValue().getActiveBits() > 64)
         {
            return false;
         }
         const auto Len = CopyLen->getZExtValue();
         const auto src_addr = Memmove->getRawSource();
         const auto dst_addr = Memmove->getRawDest();
         const auto src_align = getSourceAlignLocal(Memmove, DL);
         const auto dst_align = getDestAlignLocal(Memmove, DL);
         bool Optimize = false;
         const auto OpSize = getLoopOperandSizeInBytesLocal(getMemcpyLoopLoweringTypeLocal(
             Memmove->getContext(), CopyLen, src_align, dst_align, src_addr, dst_addr, DL, false, Optimize));
         if(Len / OpSize + Len % OpSize > NOLOOP_THRESHOLD)
         {
            return false;
         }
         llvm::SmallVector<MemPiece, 16> Pieces;
         getUniformPieces(Len, OpSize, Pieces);
         for(auto Offset = Len - Len % OpSize; Offset < Len; ++Offset)
         {
            Pieces.push_back({Offset, 1, nullptr});
         }
         LLVM_DEBUG(llvm::dbgs() << "memmove expanded into " << Pieces.size() << " loads and stores\n");
         llvm::IRBuilder<> Builder(Memmove);
         const auto SameSize = haveSameSize(Pieces);
         const auto TypeOfLen = CopyLen->getType();
         llvm::SmallVector<llvm::Value*, 16> Loads;
         for(const auto& P : Pieces)
         {
            const auto Ty = Builder.getIntNTy(static_cast<unsigned>(P.Size * 8));
            Loads.push_back(createAlignedLoadLocal(Builder, Ty,
                                                   getPieceAddress(Builder, src_addr, P, Ty, SameSize, TypeOfLen),
                                                   static_cast<unsigned>(llvm::MinAlign(src_align, P.Offset)), false));
         }
         for(size_t i = 0; i < Pieces.size(); ++i)
         {
            const auto& P = Pieces[i];
            createAlignedStoreLocal(Builder, Loads[i],
                                    getPieceAddress(Builder, dst_addr, P, Loads[i]->getType(), SameSize, TypeOfLen),
                                    static_cast<unsigned>(llvm::MinAlign(dst_align, P.Offset)), false);
         }
         return true;
      }

    public:
      static char ID;

      expandMemOps() : ModulePass(ID)
      {
         initializeTargetTransformInfoWrapperPassPass(*PassRegistry::getPassRegistry());
         initializeLoopPassPass(*PassRegistry::getPassRegistry());
      }

#if PANDA_LLVM_CLANG_MAJOR >= 13
      expandMemOps(const expandMemOps&) : expandMemOps()
      {
      }
#endif

      bool exec(Module& M, llvm::function_ref<llvm::TargetTransformInfo&(llvm::Function&)> GetTTI
#if PANDA_LLVM_CLANG_MAJOR >= 16
                ,
                llvm::function_ref<llvm::ScalarEvolution&(llvm::Function&)> GetSE
#endif
      )
      {
#if PANDA_LLVM_CLANG_MAJOR < 13
         if(skipModule(M))
         {
            return false;
         }
#endif
         LLVM_DEBUG(llvm::dbgs() << "Running mem ops expansion on " << M.getFunctionList().size() << " functions\n");

         auto DL = &M.getDataLayout();
         auto res = false;
         std::set<std::string> PipelinedFunctions;
         std::set<std::string> PipeliningOptions;
         bool AllPipelined = false;
         readPipelinedFunctions(PipelinedFunctions, PipeliningOptions, AllPipelined);
         auto currFuncIterator = M.getFunctionList().begin();
         while(currFuncIterator != M.getFunctionList().end())
         {
            auto& F = *currFuncIterator;
            LLVM_DEBUG(llvm::dbgs() << "  Function " << F.getName().str() << "\n");
            llvm::SmallVector<llvm::MemIntrinsic*, 4> MemCalls;
            for(auto& BI : F)
            {
               for(auto& I : BI)
               {
                  if(auto InstrCall = dyn_cast<llvm::MemIntrinsic>(&I))
                  {
                     LLVM_DEBUG({
                        llvm::dbgs() << "    Found mem intrinsic: ";
                        InstrCall->print(llvm::dbgs(), true);
                        llvm::dbgs() << "\n";
                     });
                     MemCalls.push_back(InstrCall);
                     LLVM_DEBUG({
                        if(auto* Memcpy = dyn_cast<llvm::MemCpyInst>(InstrCall))
                        {
                           if(dyn_cast<llvm::ConstantInt>(Memcpy->getLength()))
                           {
                              llvm::dbgs() << "    Found a memcpy with a constant number of iterations\n";
                           }
                           else
                           {
                              llvm::dbgs() << "    Found a memcpy with an unknown number of iterations\n";
                           }
                        }
                        else if(dyn_cast<llvm::MemSetInst>(InstrCall))
                        {
                           llvm::dbgs() << "    Found a memset intrinsic\n";
                        }
                     });
                  }
               }
            }
            for(auto& MemCall : MemCalls)
            {
               MemCall = widenLength(MemCall, DL);
            }
            // The mem* intrinsic calls in a pipelined function, or in a pipelined loop, are expanded without loops:
            // every loop there must be unrolled, and these loops are created after the unrolling. Decided before the
            // CFG changes.
            llvm::SmallVector<bool, 4> NoLoop;
            llvm::SmallVector<bool, 4> InLoop;
            if(!MemCalls.empty())
            {
               llvm::DominatorTree DT(F);
               llvm::LoopInfo LI(DT);
               // A function that keeps a loop, its own or the one of an intrinsic that cannot be expanded without it,
               // is not pipelined by bambu: its intrinsics are expanded as in any other function.
               const auto FunctionPipelined =
                   isPipelinedFunction(F, PipelinedFunctions, PipeliningOptions, AllPipelined) && LI.empty() &&
                   std::none_of(MemCalls.begin(), MemCalls.end(),
                                [&](llvm::MemIntrinsic* MemCall) { return alwaysNeedsLoop(MemCall, DL); });
               for(auto MemCall : MemCalls)
               {
                  InLoop.push_back(LI.getLoopFor(MemCall->getParent()) != nullptr);
                  NoLoop.push_back(FunctionPipelined || isInPipelinedLoop(LI.getLoopFor(MemCall->getParent())));
                  LLVM_DEBUG(if(NoLoop.back()) llvm::dbgs() << "    in pipelined code: expanded without loops\n");
               }
            }
            // Transform mem* intrinsic calls.
            for(size_t MemCallIndex = 0; MemCallIndex < MemCalls.size(); ++MemCallIndex)
            {
               const auto MemCall = MemCalls[MemCallIndex];
               bool do_erase;
               do_erase = false;
               if(auto Memcpy = dyn_cast<llvm::MemCpyInst>(MemCall))
               {
                  auto CI = dyn_cast<llvm::ConstantInt>(Memcpy->getLength());
                  if(CI)
                  {
                     LLVM_DEBUG(llvm::dbgs() << "Expanding memcpy constant\n");
                     createMemCpyLoopKnownSizeLocal(Memcpy, Memcpy->getRawSource(), Memcpy->getRawDest(), CI,
                                                    getSourceAlignLocal(Memcpy, DL), getDestAlignLocal(Memcpy, DL),
                                                    Memcpy->isVolatile(), Memcpy->isVolatile(), DL,
                                                    NoLoop[MemCallIndex], InLoop[MemCallIndex]);
                     do_erase = true;
                     res = true;
                  }
#if PANDA_LLVM_CLANG_MAJOR >= 5
                  else
                  {
                     LLVM_DEBUG(llvm::dbgs() << "Expanding memcpy as loop\n");
                     const auto& TTI = GetTTI(F);
#if PANDA_LLVM_CLANG_MAJOR >= 16
                     auto& SE = GetSE(F);
                     expandMemCpyAsLoop(Memcpy, TTI, &SE);
#else
                     expandMemCpyAsLoop(Memcpy, TTI);
#endif
                     do_erase = true;
                     res = true;
                  }
#endif
               }
               else if(auto Memmove = dyn_cast<llvm::MemMoveInst>(MemCall))
               {
                  LLVM_DEBUG(llvm::dbgs() << "Expanding memmove\n");
                  const auto CI = dyn_cast<llvm::ConstantInt>(Memmove->getLength());
                  if(NoLoop[MemCallIndex] && CI && expandMemMoveWithoutLoopLocal(Memmove, CI, DL))
                  {
                     do_erase = true;
                     res = true;
                  }
#if PANDA_LLVM_CLANG_MAJOR >= 5
                  else
                  {
                     const auto& TTI = GetTTI(F);
                     expandMemMoveAsLoop(Memmove, TTI);
                     do_erase = true;
                     res = true;
                  }
#endif
               }
               else if(auto Memset = dyn_cast<llvm::MemSetInst>(MemCall))
               {
                  LLVM_DEBUG(llvm::dbgs() << "Expanding memset\n");
                  expandMemSetAsLoopLocal(Memset, DL, NoLoop[MemCallIndex]);
                  do_erase = true;
                  res = true;
               }
               if(do_erase)
               {
                  MemCall->eraseFromParent();
               }
            }
            ++currFuncIterator;
         }
         return res;
      }

      bool runOnModule(Module& M) override
      {
         auto GetTTI = [&](llvm::Function& F) -> llvm::TargetTransformInfo& {
            return getAnalysis<llvm::TargetTransformInfoWrapperPass>().getTTI(F);
         };
#if PANDA_LLVM_CLANG_MAJOR >= 16
         auto GetSE = [&](llvm::Function& F) -> llvm::ScalarEvolution& {
            return getAnalysis<llvm::ScalarEvolutionWrapperPass>(F).getSE();
         };
#endif
         return exec(M, GetTTI
#if PANDA_LLVM_CLANG_MAJOR >= 16
                     ,
                     GetSE
#endif
         );
      }

      StringRef getPassName() const override
      {
         return "expandMemOps";
      }

      void getAnalysisUsage(AnalysisUsage& AU) const override
      {
         getLoopAnalysisUsage(AU);
         AU.addRequired<TargetTransformInfoWrapperPass>();
#if PANDA_LLVM_CLANG_MAJOR >= 16
         AU.addRequired<ScalarEvolutionWrapperPass>();
#endif
      }

#if PANDA_LLVM_CLANG_MAJOR >= 13
      llvm::PreservedAnalyses run(llvm::Module& M, llvm::ModuleAnalysisManager& MAM)
      {
         LLVM_DEBUG(llvm::dbgs() << "Running mem ops expansion\n");
         auto& FAM = MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
         auto GetTTI = [&](llvm::Function& F) -> llvm::TargetTransformInfo& {
            return FAM.getResult<llvm::TargetIRAnalysis>(F);
         };
#if PANDA_LLVM_CLANG_MAJOR >= 16
         auto GetSE = [&](llvm::Function& F) -> llvm::ScalarEvolution& {
            return FAM.getResult<ScalarEvolutionAnalysis>(F);
         };
#endif
         const auto changed = exec(M, GetTTI
#if PANDA_LLVM_CLANG_MAJOR >= 16
                                   ,
                                   GetSE
#endif
         );
         return (changed ? llvm::PreservedAnalyses::none() : llvm::PreservedAnalyses::all());
      }
#endif
   };

   char expandMemOps::ID = 0;
} // namespace llvm

#if !defined(_WIN32)
static llvm::RegisterPass<llvm::expandMemOps> XPass("expandMemOps", "Make all private/static but the top function",
                                                    false /* Only looks at CFG */, false /* Analysis Pass */);
#endif

#if PANDA_LLVM_CLANG_MAJOR >= 13
llvm::PassPluginLibraryInfo getexpandMemOpsPluginInfo()
{
   return {LLVM_PLUGIN_API_VERSION, "expandMemOps", "v0.12", [](llvm::PassBuilder& PB) {
              const auto load = [](llvm::ModulePassManager& MPM) {
                 llvm::FunctionPassManager FPM;
                 FPM.addPass(llvm::InstCombinePass());
                 FPM.addPass(llvm::UnifyFunctionExitNodesPass());
                 MPM.addPass(llvm::createModuleToFunctionPassAdaptor(std::move(FPM)));
                 MPM.addPass(llvm::expandMemOps());
                 return true;
              };
              PB.registerPipelineParsingCallback([&](llvm::StringRef Name, llvm::ModulePassManager& MPM,
                                                     llvm::ArrayRef<llvm::PassBuilder::PipelineElement>) {
                 if(Name == "expandMemOps")
                 {
                    return load(MPM);
                 }
                 return false;
              });
              PB.registerOptimizerLastEPCallback([&](llvm::ModulePassManager& MPM,
#if PANDA_LLVM_CLANG_MAJOR < 16
                                                     llvm::PassBuilder::OptimizationLevel
#else
                                                     llvm::OptimizationLevel
#endif
                                                 ) { return load(MPM); });
           }};
}

// This part is the new way of registering your pass
extern "C" ::llvm::PassPluginLibraryInfo LLVM_ATTRIBUTE_WEAK __attribute__((visibility("default")))
llvmGetPassPluginInfo()
{
   return getexpandMemOpsPluginInfo();
}
#else
#if ADD_RSP
// This function is of type PassManagerBuilder::ExtensionFn
static void loadPass(const llvm::PassManagerBuilder&, llvm::legacy::PassManagerBase& PM)
{
   PM.add(llvm::createInstructionCombiningPass(1000));
   PM.add(llvm::createUnifyFunctionExitNodesPass());
   PM.add(new llvm::expandMemOps());
}

// These constructors add our pass to a list of global extensions.
static llvm::RegisterStandardPasses expandMemOps_Ox(llvm::PassManagerBuilder::EP_OptimizerLast, loadPass);
#endif
#endif
