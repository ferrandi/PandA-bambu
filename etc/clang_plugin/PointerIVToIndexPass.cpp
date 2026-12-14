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
 * element, so no bank holds it. The end may also be known only at run time, or be another walking pointer.
 */
#ifndef NDEBUG
#define NDEBUG
#endif

#include "ArrPart.hpp"
#include "PointerIVToIndexPass.hpp"
#include "llvm/Config/llvm-config.h"
#include "llvm/IR/Module.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Operator.h"
#include "llvm/IR/ValueHandle.h"
#include "llvm/Transforms/Utils/Local.h"

using namespace llvm;

namespace
{
/// A pointer as an object moved by a constant number of bytes and by single-index GEPs: object + offset +
/// sum(index * size), computed with nsw since the pointers stay inside their object.
struct PointerTerms
{
   Value* object = nullptr;
   APInt offset;
   SmallVector<std::pair<Value*, uint64_t>, 2> scaled;
};

#if LLVM_VERSION_MAJOR >= 10
PointerTerms termsOf(const DataLayout& DL, Value* ptr)
{
   PointerTerms terms;
   terms.offset = APInt(DL.getIndexTypeSizeInBits(ptr->getType()), 0);
   for(unsigned depth = 0;; ++depth)
   {
      APInt constant(terms.offset.getBitWidth(), 0);
      ptr = ptr->stripAndAccumulateConstantOffsets(DL, constant, /*AllowNonInbounds=*/true);
      terms.offset += constant;
      auto* gep = dyn_cast<GEPOperator>(ptr);
      if(gep == nullptr || gep->getNumIndices() != 1 || depth == 4)
      {
         terms.object = ptr;
         return terms;
      }
      terms.scaled.emplace_back(*gep->idx_begin(), DL.getTypeAllocSize(gep->getSourceElementType()));
      ptr = gep->getPointerOperand();
   }
}

Value* emitOffset(IRBuilder<>& B, Type* idxTy, const PointerTerms& terms)
{
   Value* offset = nullptr;
   for(const auto& term : terms.scaled)
   {
      Value* index = B.CreateSExtOrTrunc(term.first, idxTy);
      if(term.second != 1)
      {
         index = B.CreateNSWMul(index, ConstantInt::get(idxTy, term.second));
      }
      offset = offset == nullptr ? index : B.CreateNSWAdd(offset, index);
   }
   if(offset == nullptr)
   {
      return ConstantInt::get(idxTy, terms.offset);
   }
   return terms.offset == 0 ? offset : B.CreateNSWAdd(offset, ConstantInt::get(idxTy, terms.offset));
}
#endif

/// Replaces a comparison of two pointers into the same object, as the exit test of `for(p = buf; p != buf + N; p++)`,
/// by the comparison of their byte offsets from the object, which may be known only at run time (buf + n) or be the
/// offset of another walking pointer (p < q). The code processed is assumed free of undefined behavior, so both
/// pointers stay inside the object or one past its end, where the signed comparison of the offsets orders them as
/// their addresses do; it also holds for the pointer one before the object that a descending loop
/// (p >= buf; p--) reaches, where the unsigned one would not.
bool rewriteCompare(ICmpInst* cmp, ArrPartCtx& arrPartCtx, Function& F)
{
#if LLVM_VERSION_MAJOR >= 10
   const DataLayout& DL = cmp->getModule()->getDataLayout();
   Value* lhs = cmp->getOperand(0);
   Value* rhs = cmp->getOperand(1);
   if(!lhs->getType()->isPointerTy())
   {
      return false;
   }
   const auto lhsTerms = termsOf(DL, lhs);
   const auto rhsTerms = termsOf(DL, rhs);
   if(lhsTerms.object != rhsTerms.object || !isPartitionedMemory(lhsTerms.object, arrPartCtx, F))
   {
      return false;
   }
   Type* idxTy = DL.getIndexType(lhs->getType());
   IRBuilder<> B(cmp);
   const auto pred = cmp->isUnsigned() ? ICmpInst::getSignedPredicate(cmp->getPredicate()) : cmp->getPredicate();
   Value* replacement =
       B.CreateICmp(pred, emitOffset(B, idxTy, lhsTerms), emitOffset(B, idxTy, rhsTerms), cmp->getName());
   cmp->replaceAllUsesWith(replacement);
   cmp->eraseFromParent();
   RecursivelyDeleteTriviallyDeadInstructions(lhs);
   RecursivelyDeleteTriviallyDeadInstructions(rhs);
   return true;
#else
   return false;
#endif
}

/// Replaces phi by gep T, start, idx; returns the GEPs built, whose comparisons are rewritten once every pointer
/// of the function is.
void processPhi(Loop* L, BasicBlock* pre, BasicBlock* latch, PHINode* phi, GetElementPtrInst* next,
                SmallVector<WeakTrackingVH, 8>& walkers)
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
   // The pointer stays inside its object, so its offset does not overflow: nsw lets LLVM count the iterations of a
   // loop whose exit compares offsets.
   Value* idxNext = bn.CreateNSWAdd(idx, ConstantInt::get(idxGepTy, step->getSExtValue()), "idx.next");
   idx->addIncoming(ConstantInt::get(idxGepTy, 0), pre);
   idx->addIncoming(idxNext, latch);

   // If start is itself a GEP, the new GEPs are chained on it, as are the GEPs using them:
   // GEPChainFold, which CSROA runs right after this pass, flattens them onto the object.
   // next is used in the loop as well when the loop was rotated (p = phi [start, pre], [p + C, latch] with the
   // accesses through p + C): it becomes gep T, start, idx + C, so that it is not left chained on the new GEP.
   if(!next->hasOneUse())
   {
      Value* stepped = bn.CreateGEP(T, start, idxNext, next->getName());
      next->replaceAllUsesWith(stepped);
      walkers.push_back(stepped);
   }
   IRBuilder<> bh(&*L->getHeader()->getFirstInsertionPt());
   Value* walker = bh.CreateGEP(T, start, idx, phi->getName());
   phi->replaceAllUsesWith(walker);
   walkers.push_back(walker);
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
   SmallVector<WeakTrackingVH, 8> walkers;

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

         processPhi(L, pre, latch, phi, next, walkers);
         changed = true;
      }
   }

   // The comparisons of two pointers into a partitioned object, now that the walking ones are offsets from it: the
   // exit tests of the loops, and the tests that skip them (buf + n == buf). Two walking pointers that are both loaded
   // or stored through are inside the object, where CSROA maps each to a bank: their comparison (p < q of two pointers
   // walking from the two ends) is left as it is, as it was with typed pointers.
   SmallPtrSet<Value*, 8> accessed;
   for(WeakTrackingVH& walker : walkers)
   {
      if(walker != nullptr && llvm::any_of(walker->uses(), [](const Use& U) {
            return isa<LoadInst>(U.getUser()) ||
                   (isa<StoreInst>(U.getUser()) && U.getOperandNo() == StoreInst::getPointerOperandIndex());
         }))
      {
         accessed.insert(walker);
      }
   }
   SmallVector<ICmpInst*, 8> compares;
   for(Instruction& I : instructions(F))
   {
      auto* cmp = dyn_cast<ICmpInst>(&I);
      if(cmp != nullptr && cmp->getOperand(0)->getType()->isPointerTy() &&
         !(accessed.count(cmp->getOperand(0)) && accessed.count(cmp->getOperand(1))))
      {
         compares.push_back(cmp);
      }
   }
   for(ICmpInst* cmp : compares)
   {
      changed |= rewriteCompare(cmp, arrPartCtx, F);
   }
   return changed;
}
