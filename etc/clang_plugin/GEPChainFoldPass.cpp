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
 * It also gives back their indices to the constant GEPs that LLVM 19 folds into a byte offset from a partitioned
 * alloca or global (`getelementptr i8, ptr %buf, i32 4` for `buf[1]`), which CSROA could not map to a bank.
 */
#ifndef NDEBUG
#define NDEBUG
#endif

#include "ArrPart.hpp"
#include "GEPChainFoldPass.hpp"
#include <llvm/IR/DataLayout.h>
#include "llvm/Config/llvm-config.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/Transforms/Utils/Local.h"

#include "debug_print.hpp"

using namespace llvm;

namespace
{

void createConcatenateGEPs(const DataLayout& DL, GEPOperator* rootGep, GetElementPtrInst* nextGep)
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

/// Fold nextGep into the GEP it is chained on, when that GEP addresses a partitioned memory. Driven by the
/// chained GEP, which is always an instruction of F, rather than by the root, whose users can span the module
/// when it is a constant expression.
bool processGEP(const DataLayout& DL, GetElementPtrInst* nextGep, ArrPartCtx& arrPartCtx,
                SmallVector<WeakTrackingVH, 8>& possibleDeadInsts)
{
   auto* rootGep = dyn_cast<GEPOperator>(nextGep->getPointerOperand());
   if (!rootGep || !lastIndexCountsElements(rootGep) || resultElementType(rootGep) != nextGep->getSourceElementType())
      return false;
   if (!isPartitionedMemory(getUnderlyingObjectCompat(rootGep->getPointerOperand(), DL), arrPartCtx,
                            *nextGep->getFunction()))
      return false;

   LLVM_DEBUG({
      dbgs() << " The following GEP can be concatenated\n";
      dbgs() << "  ";
      rootGep->print(dbgs());
      dbgs() << "  ";
      nextGep->print(dbgs());
      dbgs() << "  =>  ";
   });
   createConcatenateGEPs(DL, rootGep, nextGep);
   LLVM_DEBUG(dbgs() << "\n");
   possibleDeadInsts.push_back(nextGep);
   return true;
}

#if LLVM_VERSION_MAJOR >= 16
// Only opaque pointers give a GEP the object itself as base whatever its source type: with typed pointers a byte GEP
// goes through a cast of the object.

/// The type of the whole partitioned object, for an alloca or a global; null for an argument, which has decayed to a
/// pointer to its elements and whose pointer does not carry their type.
Type* wholeObjectType(Value* base)
{
   if(auto* AI = dyn_cast<AllocaInst>(base))
   {
      return AI->getAllocatedType();
   }
   if(auto* GV = dyn_cast<GlobalVariable>(base))
   {
      return GV->getValueType();
   }
   return nullptr;
}

/// True when every user of ptr loads or stores through it a value as large as an element of type elemTy, so that the
/// access stays inside that element, so inside one bank, or indexes from it in elements of type elemTy
/// (`int* p = &buf[4]; p[k]`): processGEP then folds that GEP into the typed one, and CSROA checks it as any other.
bool onlyElementAccesses(const DataLayout& DL, Value* ptr, Type* elemTy)
{
   const auto size = DL.getTypeStoreSize(elemTy);
   for(User* U : ptr->users())
   {
      if(auto* G = dyn_cast<GetElementPtrInst>(U))
      {
         if(G->getPointerOperand() != ptr || G->getSourceElementType() != elemTy)
         {
            return false;
         }
         continue;
      }
      if(auto* L = dyn_cast<LoadInst>(U))
      {
         if(DL.getTypeStoreSize(L->getType()) != size)
         {
            return false;
         }
         continue;
      }
      auto* S = dyn_cast<StoreInst>(U);
      if(S == nullptr || S->getPointerOperand() != ptr || DL.getTypeStoreSize(S->getValueOperand()->getType()) != size)
      {
         return false;
      }
   }
   return true;
}

/// LLVM 19 folds a constant GEP of an object into a byte offset from it (`getelementptr i8, ptr %buf, i32 4` for
/// buf[1]), which has no index per dimension for CSROA to select a bank. Returns the GEP of the object's own type
/// that addresses the same element with one index per array dimension, built at B, or null when the offset does not
/// fall on an element accessed as a whole.
Value* typedConstantGEP(const DataLayout& DL, GEPOperator* gep, IRBuilder<>& B)
{
   Value* base = gep->getPointerOperand();
   Type* objTy = wholeObjectType(base);
   if(objTy == nullptr || gep->getSourceElementType() == objTy || !gep->hasAllConstantIndices())
   {
      return nullptr;
   }
   APInt offset(DL.getIndexTypeSizeInBits(gep->getType()), 0);
   if(!gep->accumulateConstantOffset(DL, offset) || offset.isNegative())
   {
      return nullptr;
   }
   Type* elemTy = objTy;
   SmallVector<APInt> apIndices = DL.getGEPIndicesForOffset(elemTy, offset);
   if(!offset.isZero() || apIndices.empty() || !apIndices.front().isZero())
   {
      return nullptr;
   }
   // An offset at the start of a row stops at the row: the partitioning needs an index for every dimension.
   while(auto* AT = dyn_cast<ArrayType>(elemTy))
   {
      apIndices.push_back(APInt(offset.getBitWidth(), 0));
      elemTy = AT->getElementType();
   }
   if(elemTy->isAggregateType() || !onlyElementAccesses(DL, gep, elemTy))
   {
      return nullptr;
   }
   SmallVector<Value*, 4> indices;
   for(const auto& idx : apIndices)
   {
      indices.push_back(B.getInt32(static_cast<uint32_t>(idx.getZExtValue())));
   }
   return gep->isInBounds() ? B.CreateInBoundsGEP(objTy, base, indices) : B.CreateGEP(objTy, base, indices);
}

/// Replace the byte offset GEPs of a partitioned object that I is or uses (typedConstantGEP).
bool typeByteOffsetGEPs(const DataLayout& DL, Instruction& I, ArrPartCtx& arrPartCtx,
                        SmallVector<WeakTrackingVH, 8>& possibleDeadInsts)
{
   bool changed = false;
   const auto partitioned = [&](GEPOperator* gep) {
      return isPartitionedMemory(gep->getPointerOperand(), arrPartCtx, *I.getFunction());
   };
   if(auto* gep = dyn_cast<GetElementPtrInst>(&I))
   {
      auto* op = cast<GEPOperator>(gep);
      if(partitioned(op))
      {
         IRBuilder<> B(gep);
         if(Value* typed = typedConstantGEP(DL, op, B))
         {
            gep->replaceAllUsesWith(typed);
            possibleDeadInsts.push_back(gep);
            changed = true;
         }
         return changed;
      }
   }
   else if(!isa<LoadInst>(I) && !isa<StoreInst>(I))
   {
      return false;
   }
   // A partitioned global: the GEP is a constant expression operand of a load, a store or a GEP chained on it,
   // replaced in this instruction only.
   for(Use& U : I.operands())
   {
      auto* gep = dyn_cast<GEPOperator>(U.get());
      if(gep == nullptr || isa<Instruction>(gep) || !partitioned(gep))
      {
         continue;
      }
      IRBuilder<> B(I.getContext());
      if(Value* typed = typedConstantGEP(DL, gep, B))
      {
         U.set(typed);
         changed = true;
      }
   }
   return changed;
}
#endif

}

bool llvm::runGEPChainFold(Function& F, ArrPartCtx& arrPartCtx)
{
   LLVM_DEBUG(dbgs() << "Started Pass: GEP Chain Fold\n");
   bool changed = false;
   const DataLayout& DL = F.getParent()->getDataLayout();
   SmallVector<WeakTrackingVH, 8> possibleDeadInsts;
   ReversePostOrderTraversal<Function*> RPOT(&F);

   for (BasicBlock* BB : RPOT)
   {
      for (Instruction& I : *BB)
      {
#if LLVM_VERSION_MAJOR >= 16
         changed |= typeByteOffsetGEPs(DL, I, arrPartCtx, possibleDeadInsts);
#endif
         auto* gep = dyn_cast<GetElementPtrInst>(&I);
         if (gep)
         {
            changed |= processGEP(DL, gep, arrPartCtx, possibleDeadInsts);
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
