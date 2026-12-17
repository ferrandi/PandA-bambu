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
 *   Copyright (C) 2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/*
 * Standalone driver (not a plugin) for UnreachableDefaultToLastCasePass: every module below is
 * valid before the pass and must still pass the verifier after it.
 *  - the `unreachable` default is shared with another predecessor and has a phi: the phi must
 *    forget the removed edge;
 *  - the last case also goes to the `unreachable` block: one of its two edges goes;
 *  - the switch has branch weights: one weight per remaining successor, the default taking the
 *    weight of the case it absorbs.
 *
 * Exit code: number of failed cases (0 = all good).
 */
#include "UnreachableDefaultToLastCasePass.hpp"

#include <llvm/AsmParser/Parser.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Metadata.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/raw_ostream.h>

#include <cstdint>
#include <vector>

namespace
{
   const char* const sharedDefaultIR = R"IR(
define i32 @shared(i32 %x, i1 %c) {
entry:
  br i1 %c, label %sw, label %err
sw:
  switch i32 %x, label %err [
    i32 0, label %a
    i32 1, label %b
  ]
a:
  ret i32 1
b:
  ret i32 2
err:
  %p = phi i32 [ 0, %entry ], [ 1, %sw ]
  unreachable
}
)IR";

   const char* const lastCaseToDefaultIR = R"IR(
define i32 @lastToErr(i32 %x, i1 %c) {
entry:
  br i1 %c, label %sw, label %err
sw:
  switch i32 %x, label %err [
    i32 0, label %a
    i32 1, label %err
  ]
a:
  ret i32 1
err:
  %p = phi i32 [ 0, %entry ], [ 1, %sw ], [ 1, %sw ]
  unreachable
}
)IR";

   const char* const weightedIR = R"IR(
define i32 @weighted(i32 %x) {
entry:
  switch i32 %x, label %err [
    i32 0, label %a
    i32 1, label %b
    i32 2, label %c
  ], !prof !0
a:
  ret i32 1
b:
  ret i32 2
c:
  ret i32 3
err:
  unreachable
}
!0 = !{!"branch_weights", i32 1, i32 10, i32 20, i32 30}
)IR";

   llvm::SwitchInst* onlySwitch(llvm::Module& M)
   {
      for(auto& F : M)
         for(auto& BB : F)
            if(auto* SW = llvm::dyn_cast<llvm::SwitchInst>(BB.getTerminator()))
               return SW;
      return nullptr;
   }

   llvm::PHINode* phiNamed(llvm::Module& M, const char* name)
   {
      for(auto& F : M)
         for(auto& BB : F)
            for(auto& I : BB)
               if(auto* phi = llvm::dyn_cast<llvm::PHINode>(&I))
                  if(phi->getName() == name)
                     return phi;
      return nullptr;
   }

   std::vector<uint64_t> branchWeights(const llvm::Instruction* I)
   {
      std::vector<uint64_t> weights;
      auto* prof = I->getMetadata(llvm::LLVMContext::MD_prof);
      if(!prof)
         return weights;
      for(unsigned i = 1; i < prof->getNumOperands(); ++i)
         if(auto* w = llvm::mdconst::dyn_extract<llvm::ConstantInt>(prof->getOperand(i)))
            weights.push_back(w->getZExtValue());
      return weights;
   }

   template <typename CheckT>
   int runCase(const char* label, const char* ir, CheckT&& check)
   {
      llvm::LLVMContext context;
      llvm::SMDiagnostic error;
      auto M = llvm::parseAssemblyString(ir, error, context);
      if(!M)
      {
         error.print(label, llvm::errs());
         return 1;
      }
      if(llvm::verifyModule(*M, &llvm::errs()))
      {
         llvm::errs() << label << ": invalid input\n";
         return 1;
      }
      llvm::UnreachableDefaultToLastCasePass pass;
      if(!pass.runOnModule(*M))
      {
         llvm::errs() << label << ": the pass changed nothing\n";
         return 1;
      }
      if(llvm::verifyModule(*M, &llvm::errs()))
      {
         llvm::errs() << label << ": invalid IR after the pass\n";
         M->print(llvm::errs(), nullptr);
         return 1;
      }
      if(!check(*M))
      {
         llvm::errs() << label << ": unexpected result\n";
         M->print(llvm::errs(), nullptr);
         return 1;
      }
      llvm::outs() << label << ": ok\n";
      return 0;
   }
} // namespace

int main()
{
   int fails = 0;
   fails += runCase("shared unreachable default", sharedDefaultIR, [](llvm::Module& M) {
      auto* SW = onlySwitch(M);
      auto* phi = phiNamed(M, "p");
      return SW && SW->getNumCases() == 1 && SW->getDefaultDest()->getName() == "b" && phi &&
             phi->getNumIncomingValues() == 1;
   });
   fails += runCase("last case to the unreachable default", lastCaseToDefaultIR, [](llvm::Module& M) {
      auto* SW = onlySwitch(M);
      auto* phi = phiNamed(M, "p");
      return SW && SW->getNumCases() == 1 && phi && phi->getNumIncomingValues() == 2;
   });
   fails += runCase("branch weights", weightedIR, [](llvm::Module& M) {
      auto* SW = onlySwitch(M);
      return SW && SW->getNumCases() == 2 && branchWeights(SW) == std::vector<uint64_t>{31, 10, 20};
   });
   return fails;
}
