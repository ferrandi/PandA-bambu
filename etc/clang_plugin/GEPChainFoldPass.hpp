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
#ifndef BAMBU_GEP_CHAIN_FOLD_PASS_HPP
#define BAMBU_GEP_CHAIN_FOLD_PASS_HPP

#include "llvm/IR/Function.h"
#include "llvm/IR/PassManager.h"

namespace llvm
{
   /// Flatten `gep S, (gep T, p, ...), ...` chains into a single GEP rooted at `p`, so that CSROA
   /// only sees accesses expressed as GEPs from the object itself. LLVM >= 16 InstCombine no
   /// longer merges a chain when that needs a new add. Returns whether F changed.
   ///
   /// It runs just before CSROA: through GEPChainFoldPass with the new pass manager
   /// (LLVM >= 13), called by CustomSROA::runOnModule with the legacy one.
   bool runGEPChainFold(Function& F);

   struct GEPChainFoldPass : public PassInfoMixin<GEPChainFoldPass>
   {
      PreservedAnalyses run(Function& F, FunctionAnalysisManager& FAM);
   };
} // namespace llvm

#endif // BAMBU_GEP_CHAIN_FOLD_PASS_HPP
