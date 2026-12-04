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
