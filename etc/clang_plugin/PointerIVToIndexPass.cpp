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
 * @file PointerIVToIndexPass.cpp
 * @brief Rewrite pointer induction variables as an index from their base, inside CSROA.
 *
 * @author Tommaso Fellegara <tommaso.fellegara@polimi.it>
 *
 * hls4ml writes outputs with `*(res++) = ...`; SROA promotes `res` to the recurrence
 * `p = phi T* [start, preheader], [gep T, p, C, latch]`, a phi that CSROA cannot redirect to
 * a partitioned memory.
 * This pass replaces `p` with `gep T, start, idx`, where `idx = phi [0, preheader], [idx + C, latch]`
 * has the DataLayout index type. GEPs left chained on it are flattened by GEPChainFoldPass.
 */
#ifndef NDEBUG
#define NDEBUG
#endif

#include "ArrPart.hpp"
#include "PointerIVToIndexPass.hpp"
#include "llvm/Config/llvm-config.h"
#include "llvm/IR/Module.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"

using namespace llvm;

namespace
{
void processPhi(Loop* L, BasicBlock* pre, BasicBlock* latch, PHINode* phi, GetElementPtrInst* next)
{
   const DataLayout& DL = pre->getModule()->getDataLayout();
   Type* T = next->getSourceElementType();
   Value* start = phi->getIncomingValueForBlock(pre);
#if LLVM_VERSION_MAJOR >= 7
   Type* idxGepTy = DL.getIndexType(next->getPointerOperandType());
#else
   Type* idxGepTy = DL.getIntPtrType(next->getPointerOperandType());
#endif

   // phi == gep T, start, idx wherever phi is live, so every use can be swapped for it.
   auto* idx = PHINode::Create(idxGepTy, 2, phi->getName() + ".idx", phi);
   auto* step = cast<ConstantInt>(next->getOperand(1));
   IRBuilder<> bn(next);
   Value* idxNext = bn.CreateAdd(idx, ConstantInt::get(idxGepTy, step->getSExtValue()), "idx.next");
   idx->addIncoming(ConstantInt::get(idxGepTy, 0), pre);
   idx->addIncoming(idxNext, latch);

   // If start is itself a GEP, the new GEP is chained on it, as are the GEPs using it:
   // GEPChainFold, which CSROA runs right after this pass, flattens them onto the object.
   IRBuilder<> bh(&*L->getHeader()->getFirstInsertionPt());
   phi->replaceAllUsesWith(bh.CreateGEP(T, start, idx, phi->getName()));
   phi->eraseFromParent();
   if(next->use_empty())
   {
      next->eraseFromParent();
   }
}

} // namespace

bool llvm::runPointerIVToIndex(Function& F, LoopInfo& LI, ArrPartCtx& arrPartCtx)
{
   bool changed = false;
   const DataLayout& DL = F.getParent()->getDataLayout();

   for(Loop* L : LI.getLoopsInPreorder())
   {
      BasicBlock* pre = L->getLoopPreheader();
      BasicBlock* latch = L->getLoopLatch();
      if(pre == nullptr || latch == nullptr)
      {
         continue;
      }

      SmallVector<PHINode*, 4> phis;
      // Pointer phis of the header walking a partitioned memory
      for(PHINode& phi : L->getHeader()->phis())
      {
         if(!phi.getType()->isPointerTy() || phi.getNumIncomingValues() != 2)
         {
            continue;
         }
         if(isPartitionedMemory(getUnderlyingObjectCompat(phi.getIncomingValueForBlock(pre), DL), arrPartCtx, F))
         {
            phis.push_back(&phi);
         }
      }

      for(PHINode* phi : phis)
      {
         // I expect that the recurrent GEP is of the form `gep phi, step`
         auto* next = dyn_cast<GetElementPtrInst>(phi->getIncomingValueForBlock(latch));
         if(next == nullptr || next->getPointerOperand() != phi || next->getNumIndices() != 1 ||
            !isa<ConstantInt>(next->getOperand(1)))
         {
            continue;
         }

         processPhi(L, pre, latch, phi, next);
         changed = true;
      }
   }
   return changed;
}
