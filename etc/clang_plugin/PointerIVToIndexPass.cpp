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
 * A comparison of `p` with another pointer into the same object, as the exit test of
 * `for(p = buf; p != buf + N; p++)`, becomes a comparison of their offsets: the end pointer is past the last
 * element, so no bank holds it.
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
#include "llvm/Transforms/Utils/Local.h"

using namespace llvm;

namespace
{
/// Replaces each equality or unsigned comparison of ptr == gep T, start, idx with another pointer to the object of
/// start at a constant offset by the same comparison of their byte offsets from the object. The code processed is
/// assumed free of undefined behavior, so both pointers stay inside the object or one past its end, where these
/// offsets are not negative and order the pointers as their addresses do.
void rewriteCompares(Value* ptr, Value* start, Value* idx, uint64_t elemSize)
{
#if LLVM_VERSION_MAJOR >= 10
   const DataLayout& DL = cast<Instruction>(idx)->getModule()->getDataLayout();
   const unsigned width = DL.getIndexTypeSizeInBits(start->getType());
   APInt startOffset(width, 0);
   Value* object = start->stripAndAccumulateConstantOffsets(DL, startOffset, /*AllowNonInbounds=*/true);
   SmallVector<ICmpInst*, 4> compares;
   for(User* user : ptr->users())
   {
      auto* cmp = dyn_cast<ICmpInst>(user);
      if(cmp != nullptr && (cmp->isEquality() || cmp->isUnsigned()))
      {
         compares.push_back(cmp);
      }
   }
   for(ICmpInst* cmp : compares)
   {
      const bool ptrOnLeft = cmp->getOperand(0) == ptr;
      Value* other = cmp->getOperand(ptrOnLeft ? 1 : 0);
      APInt otherOffset(width, 0);
      if(other == ptr ||
         other->stripAndAccumulateConstantOffsets(DL, otherOffset, /*AllowNonInbounds=*/true) != object)
      {
         continue;
      }
      IRBuilder<> B(cmp);
      Value* offset = elemSize == 1 ? idx : B.CreateMul(idx, ConstantInt::get(idx->getType(), elemSize));
      if(startOffset != 0)
      {
         offset = B.CreateAdd(offset, ConstantInt::get(idx->getType(), startOffset));
      }
      Value* bound = ConstantInt::get(idx->getType(), otherOffset);
      const auto pred = ptrOnLeft ? cmp->getPredicate() : cmp->getSwappedPredicate();
      Value* replacement = B.CreateICmp(pred, offset, bound, cmp->getName());
      cmp->replaceAllUsesWith(replacement);
      cmp->eraseFromParent();
      RecursivelyDeleteTriviallyDeadInstructions(other);
   }
#endif
}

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

   const uint64_t elemSize = DL.getTypeAllocSize(T);
   rewriteCompares(phi, start, idx, elemSize);
   rewriteCompares(next, start, idxNext, elemSize);

   // If start is itself a GEP, the new GEPs are chained on it, as are the GEPs using them:
   // GEPChainFold, which CSROA runs right after this pass, flattens them onto the object.
   // next is used in the loop as well when the loop was rotated (p = phi [start, pre], [p + C, latch] with the
   // accesses through p + C): it becomes gep T, start, idx + C, so that it is not left chained on the new GEP.
   if(!next->hasOneUse())
   {
      next->replaceAllUsesWith(bn.CreateGEP(T, start, idxNext, next->getName()));
   }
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
