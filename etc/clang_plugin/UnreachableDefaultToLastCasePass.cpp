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
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"

using namespace llvm;

namespace
{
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
            errBBs.insert(SW->getDefaultDest());
            // one edge from SW to the last case's block goes, one comes: its phis stay valid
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
