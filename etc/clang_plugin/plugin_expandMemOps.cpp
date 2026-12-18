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

#include <cxxabi.h>

#define PEEL_THRESHOLD 16

#define DEBUG_TYPE "expand-mem-ops"

#if PANDA_LLVM_CLANG_MAJOR >= 5
#include "LowerMemIntrinsics.cpp"
#endif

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
       * @param AllInt cleared when one of the scalars is not an integer
       * @return the size of the scalars, or 0 when the bytes are not whole scalars of one size
       */
      uint64_t getUniformScalarSize(llvm::Type* Ty, uint64_t Offset, uint64_t Len, const llvm::DataLayout* DL,
                                    bool& AllInt)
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
                  const auto S = getUniformScalarSize(FT, 0, FS, DL, AllInt);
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
               AllInt &= Ty->isIntegerTy();
               return ElSize;
            }
            return 0;
         }
      }

      /**
       * Size in bytes of the elements of the object addressed by Addr that the Len bytes starting at Addr are made
       * of. The type of the object comes from the alloca or the global variable Addr points into, or from the GEP that
       * computes Addr, so that it does not depend on the pointer types (opaque since LLVM 15).
       * @param AllInt cleared when one of the elements is not an integer
       * @return the size of the elements, or 0 when the bytes are not whole elements of one size or the type of the
       * object is not known
       */
      uint64_t getAccessedElementSize(llvm::Value* Addr, uint64_t Len, const llvm::DataLayout* DL, bool& AllInt)
      {
         if(Len == 0)
         {
            return 0;
         }
#if PANDA_LLVM_CLANG_MAJOR >= 8
         llvm::APInt Offset(DL->getIndexTypeSizeInBits(Addr->getType()), 0);
#else
         llvm::APInt Offset(DL->getPointerTypeSizeInBits(Addr->getType()), 0);
#endif
         const auto Base = Addr->stripAndAccumulateInBoundsConstantOffsets(*DL, Offset);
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
            Ty = GEP->getResultElementType();
         }
         if(!Ty || Offset.isNegative())
         {
            return 0;
         }
         return getUniformScalarSize(Ty, Offset.getZExtValue(), Len, DL, AllInt);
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
            // Copy element by element when both sides are arrays of integers of the same size, so that the copy
            // accesses them with the same data size as the rest of the code does.
            const auto Len = Length->getZExtValue();
            auto SrcAllInt = true;
            auto DstAllInt = true;
            const auto SrcElSize = getAccessedElementSize(src_addr, Len, DL, SrcAllInt);
            const auto DstElSize = getAccessedElementSize(dst_addr, Len, DL, DstAllInt);
            if(SrcAllInt && DstAllInt && SrcElSize != 0 && SrcElSize == DstElSize && SrcElSize <= 8 &&
               llvm::isPowerOf2_64(SrcElSize) && SrcElSize <= src_align && DstElSize <= dst_align)
            {
               Optimize = true;
               LLVM_DEBUG(llvm::dbgs() << "memcpy can be optimized\n");
               LLVM_DEBUG(llvm::dbgs() << "Element size=" << SrcElSize << "\n");
               return llvm::Type::getIntNTy(Context, static_cast<unsigned>(SrcElSize * 8));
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

      void createMemCpyLoopKnownSizeLocal(llvm::Instruction* InsertBefore, llvm::Value* src_addr, llvm::Value* dst_addr,
                                          llvm::ConstantInt* CopyLen, unsigned src_align, unsigned dst_align,
                                          bool src_volatile, bool dst_volatile, const llvm::DataLayout* DL)
      {
         LLVM_DEBUG(llvm::dbgs() << "src: align: " << src_align << ", volatile: " << src_volatile << "\n");
         LLVM_DEBUG(llvm::dbgs() << "dst: align: " << dst_align << ", volatile: " << dst_volatile << "\n");
         // No need to expand zero length copies.
         if(CopyLen->isZero())
         {
            return;
         }

         llvm::BasicBlock* PreLoopBB = InsertBefore->getParent();
         llvm::BasicBlock* PostLoopBB = nullptr;
         llvm::Function* ParentFunc = PreLoopBB->getParent();
         llvm::LLVMContext& Ctx = PreLoopBB->getContext();

         bool PeelCandidate = false;
         const auto TypeOfCopyLen = CopyLen->getType();
         const auto LoopOpType = getMemcpyLoopLoweringTypeLocal(Ctx, CopyLen, src_align, dst_align, src_addr, dst_addr,
                                                                DL, src_volatile || dst_volatile, PeelCandidate);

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
         // Peel the copy from a whole local or global object into a non-global destination.
         const auto src_base = src_addr->stripPointerCasts();
         const auto dst_base = dst_addr->stripPointerCasts();
         const auto srcIsAlloca = llvm::isa<llvm::AllocaInst>(src_base);
         const auto srcGlobal = llvm::dyn_cast<llvm::GlobalVariable>(src_base);
         if(srcIsAlloca)
         {
            do_unrolling &= (LoopEndCount <= PEEL_THRESHOLD);
         }
         else if(srcGlobal)
         {
            do_unrolling &= (srcGlobal->isConstant() || (LoopEndCount <= PEEL_THRESHOLD));
         }

         if(do_unrolling && !src_volatile && !dst_volatile && (srcIsAlloca || srcGlobal) &&
            !llvm::isa<llvm::Constant>(dst_base) && PeelCandidate)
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
               auto* Load =
#if PANDA_LLVM_CLANG_MAJOR <= 11
                   Builder.CreateLoad(SrcGEP, src_volatile);
#else
                   Builder.CreateLoad(LoopOpType, SrcGEP, src_volatile);
#endif
               auto* DstGEP =
                   Builder.CreateInBoundsGEP(LoopOpType, dstAddress, llvm::ConstantInt::get(TypeOfCopyLen, LI));
               Builder.CreateStore(Load, DstGEP, dst_volatile);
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
            auto* Load =
#if PANDA_LLVM_CLANG_MAJOR <= 11
                LoopBuilder.CreateLoad(SrcGEP, src_volatile);
#else
                LoopBuilder.CreateLoad(LoopOpType, SrcGEP, src_volatile);
#endif
            auto* DstGEP = LoopBuilder.CreateInBoundsGEP(LoopOpType, dst_addr, LoopIndex);
            LoopBuilder.CreateStore(Load, DstGEP, dst_volatile);

            auto* NewIndex = LoopBuilder.CreateAdd(LoopIndex, llvm::ConstantInt::get(TypeOfCopyLen, 1U));
            LoopIndex->addIncoming(NewIndex, LoopBB);

            // Create the loop branch condition.
            llvm::Constant* LoopEndCI = llvm::ConstantInt::get(TypeOfCopyLen, LoopEndCount);
            LoopBuilder.CreateCondBr(LoopBuilder.CreateICmpULT(NewIndex, LoopEndCI), LoopBB, PostLoopBB);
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

      void expandMemSetAsLoopLocal(llvm::MemSetInst* Memset, const llvm::DataLayout* DL)
      {
         llvm::Instruction* InsertBefore = Memset;
         llvm::Value* dst_addr = Memset->getRawDest();
         llvm::Value* CopyLen = Memset->getLength();
         llvm::Value* SetValue = Memset->getValue();
         const auto DstAlign = getDestAlignLocal(Memset, DL);
         bool IsVolatile = Memset->isVolatile();
         llvm::Type* TypeOfCopyLen = CopyLen->getType();
         llvm::BasicBlock* OrigBB = InsertBefore->getParent();
         llvm::Function* F = OrigBB->getParent();
         llvm::BasicBlock* NewBB = OrigBB->splitBasicBlock(InsertBefore, "split");
         llvm::BasicBlock* LoopBB = llvm::BasicBlock::Create(F->getContext(), "loadstoreloop", F, NewBB);

         // Size in bytes of the stores. A constant byte set over a constant length is stored with the size of the
         // elements of the destination, so that the destination keeps being accessed with one data size; when they are
         // not known, with the size its alignment allows. The length must be a multiple of that size.
         uint64_t StoreSize = 1;
         const auto ConstLen = llvm::dyn_cast<llvm::ConstantInt>(CopyLen);
         const auto ConstValue = llvm::dyn_cast<llvm::ConstantInt>(SetValue);
         if(ConstLen && ConstValue && ConstLen->getValue().getActiveBits() <= 64)
         {
            const auto Len = ConstLen->getZExtValue();
            auto AllInt = true;
            StoreSize = getAccessedElementSize(dst_addr, Len, DL, AllInt);
            if(StoreSize == 0 || StoreSize > 8 || !llvm::isPowerOf2_64(StoreSize))
            {
               StoreSize = std::min<uint64_t>(DstAlign, 8);
            }
            while(StoreSize > 1 && Len % StoreSize != 0)
            {
               StoreSize /= 2;
            }
         }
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
#if PANDA_LLVM_CLANG_MAJOR >= 11
            LoopBuilder.CreateAlignedStore(SetValue,
                                           LoopBuilder.CreateInBoundsGEP(SetValue->getType(), dst_addr, LoopIndex),
                                           llvm::MaybeAlign(StoreAlign), IsVolatile);
#else
            LoopBuilder.CreateAlignedStore(SetValue,
                                           LoopBuilder.CreateInBoundsGEP(SetValue->getType(), dst_addr, LoopIndex),
                                           StoreAlign, IsVolatile);
#endif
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
            // Transform mem* intrinsic calls.
            for(llvm::MemIntrinsic* MemCall : MemCalls)
            {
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
                                                    Memcpy->isVolatile(), Memcpy->isVolatile(), DL);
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
#if PANDA_LLVM_CLANG_MAJOR >= 5
                  const auto& TTI = GetTTI(F);
                  expandMemMoveAsLoop(Memmove, TTI);
                  do_erase = true;
                  res = true;
#endif
               }
               else if(auto Memset = dyn_cast<llvm::MemSetInst>(MemCall))
               {
                  LLVM_DEBUG(llvm::dbgs() << "Expanding memset\n");
                  expandMemSetAsLoopLocal(Memset, DL);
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
