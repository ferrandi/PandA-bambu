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
#ifndef BAMBU_UNREACHABLE_DEFAULT_TO_LAST_CASE_PASS_HPP
#define BAMBU_UNREACHABLE_DEFAULT_TO_LAST_CASE_PASS_HPP

#include "llvm/Config/llvm-config.h"
#include "llvm/IR/PassManager.h"
#include <llvm/ADT/StringRef.h>
#include <llvm/Pass.h>

namespace llvm
{
   /// Gives each `unreachable` switch default to the last case. Only for the end of the pipeline,
   /// when LLVM no longer transforms the switches.
   struct UnreachableDefaultToLastCasePass : public ModulePass
#if LLVM_VERSION_MAJOR >= 13
       ,
                                public PassInfoMixin<UnreachableDefaultToLastCasePass>
#endif
   {
      static char ID;
      UnreachableDefaultToLastCasePass() : ModulePass(ID)
      {
      }
#if LLVM_VERSION_MAJOR >= 13
      UnreachableDefaultToLastCasePass(const UnreachableDefaultToLastCasePass&) : UnreachableDefaultToLastCasePass()
      {
      }
      PreservedAnalyses run(Module& M, ModuleAnalysisManager& AM);
#endif
      bool runOnModule(Module& M) override;
      StringRef getPassName() const override
      {
         return "UNREACHABLE-DEFAULT-TO-LAST-CASE";
      }
   };
} // end namespace llvm

#endif // BAMBU_UNREACHABLE_DEFAULT_TO_LAST_CASE_PASS_HPP
