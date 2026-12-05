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
/*
 * @author Tommaso Fellegara <tommaso.fellegara@polimi.it>
 *
 */
#include "UnreachableDefaultToLastCasePass.hpp"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/MDBuilder.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"

#include <algorithm>
#include <cstdint>

using namespace llvm;

namespace
{
   /// The `branch_weights` of a switch list the default first and then the cases in order. The
   /// default takes over the paths of the last case, which leaves the list: the two weights are
   /// added and the last one dropped. A list that does not match the switch is removed rather
   /// than left wrong.
   void moveLastCaseWeightToDefault(SwitchInst* SW)
   {
      auto* prof = SW->getMetadata(LLVMContext::MD_prof);
      if(!prof)
         return;
      auto* name = prof->getNumOperands() > 0 ? dyn_cast<MDString>(prof->getOperand(0)) : nullptr;
      if(!name || name->getString() != "branch_weights")
         return;
      // newer LLVMs may put more strings (e.g. "expected") between the name and the weights
      unsigned firstWeight = 1;
      while(firstWeight < prof->getNumOperands() && isa<MDString>(prof->getOperand(firstWeight)))
         ++firstWeight;
      SmallVector<uint64_t, 8> weights;
      for(unsigned i = firstWeight; i < prof->getNumOperands(); ++i)
      {
         auto* weight = mdconst::dyn_extract<ConstantInt>(prof->getOperand(i));
         if(!weight)
         {
            SW->setMetadata(LLVMContext::MD_prof, nullptr);
            return;
         }
         weights.push_back(weight->getZExtValue());
      }
      if(weights.size() != SW->getNumCases() + 1)
      {
         SW->setMetadata(LLVMContext::MD_prof, nullptr);
         return;
      }
      weights.front() += weights.back();
      weights.pop_back();
      // the weights are 32 bits wide in every LLVM that emits them for a switch
      SmallVector<uint32_t, 8> narrowed;
      for(auto w : weights)
         narrowed.push_back(static_cast<uint32_t>(std::min<uint64_t>(w, UINT32_MAX)));
      SW->setMetadata(LLVMContext::MD_prof, MDBuilder(SW->getContext()).createBranchWeights(narrowed));
   }

   /// A switch whose default is `unreachable` gives that edge to its last case. Done only once
   /// LLVM is done with the switches: there the `unreachable` default is what tells LLVM the
   /// cases are all the values (a switch.table needs no range check, for example), while
   /// bambu keeps an edge to every `unreachable` block, which ends the block it sits in.
   bool unreachableDefaultToLastCase(Module& M)
   {
      bool changed = false;
      SmallPtrSet<BasicBlock*, 4> errBBs;
      for(auto& F : M)
      {
         for(auto& BB : F)
         {
            auto* SW = dyn_cast<SwitchInst>(BB.getTerminator());
            if(!SW || SW->getNumCases() == 0 || !isa<UnreachableInst>(SW->getDefaultDest()->getFirstNonPHIOrDbg()))
               continue;
            auto* oldDefault = SW->getDefaultDest();
            errBBs.insert(oldDefault);
            moveLastCaseWeightToDefault(SW);
            // One edge from SW to the last case's block goes, one comes: its phis stay valid. The
            // old default loses one edge from BB (it may also be that last case's block): it can
            // have other predecessors, and then phis that must forget this edge. Done while BB is
            // still a predecessor, as older LLVMs assert.
            oldDefault->removePredecessor(&BB, /*KeepOneInputPHIs=*/true);
            auto last = SW->case_end();
            --last; // no std::prev or ->: LLVM 4 case iterators are not std iterators
            SW->setDefaultDest((*last).getCaseSuccessor());
            SW->removeCase(last);
            changed = true;
         }
      }
      for(auto* errBB : errBBs)
         if(pred_empty(errBB))
            errBB->eraseFromParent();
      return changed;
   }
} // namespace

namespace llvm
{
   bool UnreachableDefaultToLastCasePass::runOnModule(Module& M)
   {
      return unreachableDefaultToLastCase(M);
   }

#if LLVM_VERSION_MAJOR >= 13
   PreservedAnalyses UnreachableDefaultToLastCasePass::run(Module& M, ModuleAnalysisManager&)
   {
      return unreachableDefaultToLastCase(M) ? PreservedAnalyses::none() : PreservedAnalyses::all();
   }
#endif

   char UnreachableDefaultToLastCasePass::ID = 0;
} // namespace llvm
