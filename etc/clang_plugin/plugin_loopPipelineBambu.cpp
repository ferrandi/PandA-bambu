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
/**
 * @file plugin_loopPipelineBambu.cpp
 * @brief Plugin binding the loop form of #pragma HLS pipeline to its loop as bambu.pipeline loop metadata
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#ifndef NDEBUG
#define NDEBUG
#endif
// #undef NDEBUG
#include "panda_clang_compat.hpp"

#include "llvm/IR/Function.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/Pass.h"
#include <llvm/ADT/StringRef.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassManager.h>
#include <llvm/InitializePasses.h>
#include <llvm/Pass.h>
#include <llvm/PassRegistry.h>
#if LLVM_VERSION_MAJOR >= 13
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Passes/PassPlugin.h>
#else
#include <llvm/Transforms/IPO/PassManagerBuilder.h>
#endif
#if LLVM_VERSION_MAJOR >= 16
#include <llvm/IRPrinter/IRPrintingPasses.h>
#else
#include <llvm/IR/IRPrintingPasses.h>
#endif
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Transforms/IPO/GlobalDCE.h>
#include <optional>

#include "debug_print.hpp"

#define PASS_PREFIX "[LoopPipelineBambu] "

using namespace llvm;

#define CREATE_FATAL_INFO(msg) (llvm::Twine(msg) + " (" + __func__ + ":" + llvm::Twine(__LINE__) + ")")
#define REPORT_FATAL_ERROR_WITH_INFO(msg)         \
   do                                             \
   {                                              \
      report_fatal_error(CREATE_FATAL_INFO(msg)); \
   } while(false)

/*
 * Second stage of the loop form of #pragma HLS pipeline (the first is PipelineHLSPragmaHandler in
 * plugin_ASTAnalyzer.cpp). At the start of the optimization pipeline, each llvm.annotation call injected by the
 * front-end is bound to the innermost loop that contains it as bambu.pipeline / bambu.pipeline.ii loop metadata and
 * erased; a second pragma on a loop that already has the metadata is an error. The loop flattening of
 * plugin_dumpBambuIrSSA.cpp keeps the metadata on a merged loop (PipelineKeepingLoopFlattenPass), and dumpBambuIr.cpp
 * writes it as pipeline_II on the blocks of the loop.
 */
namespace
{
   /// Returns false, leaving the loop unchanged, when the loop already has a pipeline hint
   bool bindPipelineHint(Loop* L, unsigned II)
   {
      LLVMContext& Ctx = L->getHeader()->getContext();

      Metadata* PipelineEntry[] = {
          MDString::get(Ctx, "bambu.pipeline"),
      };

      Metadata* IIEntry[] = {MDString::get(Ctx, "bambu.pipeline.ii"),
                             ConstantAsMetadata::get(ConstantInt::get(Type::getInt32Ty(Ctx), II))};
      MDNode* PipelineNode = MDNode::get(Ctx, PipelineEntry);
      MDNode* IINode = MDNode::get(Ctx, IIEntry);

      SmallVector<Metadata*, 4> MDs;
      MDs.push_back(nullptr); // self-ref placeholder, filled below

      // Preserve any pre-existing loop metadata (other pragmas, !llvm.loop.unroll, etc.)
      if(MDNode* Old = L->getLoopID())
         for(unsigned i = 1; i < Old->getNumOperands(); ++i)
         {
            auto* Entry = dyn_cast<MDNode>(Old->getOperand(i));
            auto* Name = Entry && Entry->getNumOperands() ? dyn_cast<MDString>(Entry->getOperand(0)) : nullptr;
            if(Name && Name->getString() == "bambu.pipeline")
               return false;
            MDs.push_back(Old->getOperand(i));
         }

      MDs.push_back(PipelineNode);
      MDs.push_back(IINode);

      MDNode* NewID = MDNode::getDistinct(Ctx, MDs);
      NewID->replaceOperandWith(0, NewID); // make it self-referential, as loop IDs must be
      L->setLoopID(NewID);
      return true;
   }

} // namespace

namespace llvm
{
   cl::opt<std::string> pandaTempPath("panda-outputdir-loopPipeline",
                                      cl::desc("Specify the directory where the bambu IR raw file will be written"),
                                      cl::value_desc("directory path"), cl::Required);

   struct LoopPipelineBambuPass : public ModulePass
#if PANDA_LLVM_CLANG_MAJOR >= 13
       ,
                                  public PassInfoMixin<LoopPipelineBambuPass>
#endif
   {
      static char ID;

      LoopPipelineBambuPass() : ModulePass(ID)
      {
         initializeLoopInfoWrapperPassPass(*PassRegistry::getPassRegistry());
      }

#if PANDA_LLVM_CLANG_MAJOR >= 13
      LoopPipelineBambuPass(const LoopPipelineBambuPass&) : LoopPipelineBambuPass()
      {
      }
#endif

      bool exec(Module& M, llvm::function_ref<llvm::LoopInfo&(llvm::Function&)> GetLI)
      {
         bool changed = false;
         SmallVector<Instruction*, 16> toErase;
         // Content of a constant C string argument (strip the inbound gep for LLVM <= 16), empty when it is not one
         const auto CString = [](Value* V) -> StringRef {
            auto* GV = dyn_cast<GlobalVariable>(V->stripInBoundsConstantOffsets());
            auto* data = GV && GV->hasInitializer() ? dyn_cast<ConstantDataSequential>(GV->getInitializer()) : nullptr;
            return data ? data->getAsCString() : StringRef();
         };

         for(auto& F : M)
         {
            if(F.isDeclaration())
               continue;

            auto& LI = GetLI(F);
            for(auto& BB : F)
            {
               for(auto& I : BB)
               {
                  auto* CI = dyn_cast<CallInst>(&I);
                  if(!CI || !CI->getCalledFunction())
                     continue;

                  // #pragma HLS pipeline expands to if(__builtin_annotation(0, "pipeline;II=N")) {} [else], i.e.
                  // llvm.annotation with the annotation string as argument 1
                  auto* fnCallee = CI->getCalledFunction();
#if LLVM_VERSION_MAJOR <= 13
                  if(!fnCallee->getName().startswith("llvm.annotation"))
                     continue;
#else
                  if(fnCallee->getIntrinsicID() != llvm::Intrinsic::annotation)
                     continue;
#endif
                  StringRef annotation = CString(CI->getArgOperand(1));
                  LLVM_DEBUG(dbgs() << PASS_PREFIX "Annotation from"; CI->print(dbgs());
                             dbgs() << " => " << annotation << "\n");

                  // Only "pipeline" or "pipeline;...": leave other user annotations alone
                  if(!annotation.consume_front("pipeline") || (!annotation.empty() && annotation.front() != ';'))
                     continue;

                  // User errors go through emitError: clang reports them as ordinary errors and fails at the end
                  // of the compilation. The annotation is erased anyway, so that the IR stays well formed.
                  // The annotation call also carries the file and line of the pragma (arguments 2 and 3)
                  const auto file = CString(CI->getArgOperand(2));
                  const auto* line = dyn_cast<ConstantInt>(CI->getArgOperand(3));
                  const std::string where =
                      !file.empty() && line ? (file + ":" + Twine(line->getZExtValue()) + ": ").str() : std::string();
                  const std::string inFunction = (" in function '" + F.getName() + "'").str();
                  const auto Error = [&](const Twine& msg) { M.getContext().emitError(where + msg + inFunction); };
                  changed = true;
                  toErase.push_back(CI);

                  // The front-end writes a decimal II, also for an II expression, which it evaluates in each function
                  // that it analyzes: a failure here means a hand-written annotation, or an expression in a function
                  // that the front-end did not analyze.
                  unsigned int II = 0;
                  if(annotation.consume_front(";II=") && annotation.getAsInteger(10, II))
                  {
                     Error(annotation == "expression" ?
                               Twine("#pragma HLS pipeline: the II expression could not be evaluated here, write the "
                                     "II as a decimal integer") :
                               "#pragma HLS pipeline: II must be a decimal integer, not '" + annotation + "'");
                     continue;
                  }

                  LLVM_DEBUG(dbgs() << "  Parsed II = " << II << "\n");
                  Loop* L = LI.getLoopFor(&BB);
                  if(!L)
                  {
                     Error("Cannot bind pipeline annotation to loop: loop not found");
                  }
                  else if(!bindPipelineHint(L, II))
                  {
                     Error("Multiple #pragma HLS pipeline for the same loop");
                  }
               }
            }
         }
         for(Instruction* I : toErase)
         {
            // llvm.annotation returns its first operand (0): the injected if then folds and the loop body goes back to
            // a single block
            I->replaceAllUsesWith(cast<CallInst>(I)->getArgOperand(0));
            I->eraseFromParent();
         }
         return changed;
      }

      bool runOnModule(Module& M) override
      {
#if PANDA_LLVM_CLANG_MAJOR < 13
         auto GetLI = [&](llvm::Function& F) -> llvm::LoopInfo& {
            return getAnalysis<llvm::LoopInfoWrapperPass>(F).getLoopInfo();
         };
         return exec(M, GetLI);
#else
         REPORT_FATAL_ERROR_WITH_INFO("Call to runOnModule not expected with current LLVM version");
         return false;
#endif
      }

      StringRef getPassName() const override
      {
         return "LoopPipelineBambuPass";
      }

      void getAnalysisUsage(AnalysisUsage& AU) const override
      {
         AU.addRequired<LoopInfoWrapperPass>();
      }

#if PANDA_LLVM_CLANG_MAJOR >= 13
      PreservedAnalyses run(Module& M, ModuleAnalysisManager& MAM)
      {
         MAM.invalidate(M, llvm::PreservedAnalyses::none());
         auto& FAM = MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
         auto GetLI = [&](llvm::Function& F) -> llvm::LoopInfo& { return FAM.getResult<llvm::LoopAnalysis>(F); };
         const auto changed = exec(M, GetLI);
         return (changed ? llvm::PreservedAnalyses::none() : llvm::PreservedAnalyses::all());
      }
#endif
   };

   char LoopPipelineBambuPass::ID = 0;

} // namespace llvm

#ifndef _WIN32
static llvm::RegisterPass<llvm::LoopPipelineBambuPass> XPass("loopPipeline",
                                                             "Transform pipeline annotations to loop attributes",
                                                             false /* Only looks at CFG */, false /* Analysis Pass */);
#endif

#if PANDA_LLVM_CLANG_MAJOR >= 13
llvm::PassPluginLibraryInfo getLoopPipelineBambuPluginInfo()
{
   return {LLVM_PLUGIN_API_VERSION, "loopPipelineBambu", "v0.1", [](llvm::PassBuilder& PB) {
              const auto load = [](llvm::ModulePassManager& MPM) {
#ifndef NDEBUG
                 // Debug only (see #undef NDEBUG at the top): dump the module before and after the pass.
                 auto createOutputStream = [](const std::string& Filename) -> std::unique_ptr<llvm::raw_fd_ostream> {
                    std::error_code EC;
                    auto OS = std::make_unique<llvm::raw_fd_ostream>(pandaTempPath + "/" + Filename, EC);
                    if(EC)
                    {
                       llvm::errs() << "Error opening " << Filename << ": " << EC.message() << "\n";
                       return nullptr;
                    }
                    return OS;
                 };

                 static auto BeforeOS = createOutputStream("before_loopPipeline.ll");
                 static auto AfterOS = createOutputStream("after_loopPipeline.ll");

                 if(BeforeOS)
                    MPM.addPass(llvm::PrintModulePass(*BeforeOS));
#endif
                 MPM.addPass(llvm::LoopPipelineBambuPass());
                 MPM.addPass(llvm::VerifierPass());
                 // Used to remove metadata global variables
                 MPM.addPass(llvm::GlobalDCEPass());
#ifndef NDEBUG
                 if(AfterOS)
                    MPM.addPass(llvm::PrintModulePass(*AfterOS));
#endif
                 return true;
              };
              PB.registerPipelineParsingCallback([&](llvm::StringRef Name, llvm::ModulePassManager& MPM,
                                                     llvm::ArrayRef<llvm::PassBuilder::PipelineElement>) {
                 if(Name == "loopPipeline")
                 {
                    return load(MPM);
                 }
                 return false;
              });
              PB.registerPipelineStartEPCallback([&](llvm::ModulePassManager& MPM,
#if PANDA_LLVM_CLANG_MAJOR < 16
                                                     llvm::PassBuilder::OptimizationLevel
#else
                                                     llvm::OptimizationLevel
#endif
                                                 ) { return load(MPM); });
           }};
}

// This part is the new way of registering your pass
extern "C" ::llvm::PassPluginLibraryInfo LLVM_ATTRIBUTE_WEAK __attribute__((visibility("default")))
llvmGetPassPluginInfo()
{
   return getLoopPipelineBambuPluginInfo();
}
#else
#if ADD_RSP
// This function is of type PassManagerBuilder::ExtensionFn
static void loadPass(const llvm::PassManagerBuilder&, llvm::legacy::PassManagerBase& PM)
{
   PM.add(new llvm::LoopPipelineBambuPass());
}

// These constructors add our pass to a list of global extensions.
// EP_EarlyAsPossible feeds the legacy FunctionPassManager, which cannot host a ModulePass:
// EP_ModuleOptimizerEarly is the earliest module-level extension point, as for the other plugins.
static llvm::RegisterStandardPasses LoopPipelineBambu_Ox(llvm::PassManagerBuilder::EP_ModuleOptimizerEarly, loadPass);
#endif
#endif
