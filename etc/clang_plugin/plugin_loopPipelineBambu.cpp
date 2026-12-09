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

namespace
{
   void bindPipelineHint(Loop* L, unsigned II)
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
            MDs.push_back(Old->getOperand(i));

      MDs.push_back(PipelineNode);
      MDs.push_back(IINode);

      MDNode* NewID = MDNode::getDistinct(Ctx, MDs);
      NewID->replaceOperandWith(0, NewID); // make it self-referential, as loop IDs must be
      L->setLoopID(NewID);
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

                  auto* fnCallee = CI->getCalledFunction();
#if LLVM_VERSION_MAJOR <= 13
                  if(!fnCallee->getName().startswith("llvm.var.annotation"))
                     continue;
#else
                  if(fnCallee->getIntrinsicID() != llvm::Intrinsic::var_annotation)
                     continue;
#endif
                  // retrieve the annotation and strip the inbound gep (for LLVM <= 16)
                  auto* annoArg = dyn_cast<GlobalVariable>(CI->getArgOperand(1)->stripInBoundsConstantOffsets());
                  if(!annoArg)
                     continue;

                  auto* data = dyn_cast<ConstantDataSequential>(annoArg->getInitializer());
                  if(!data)
                     continue;

                  StringRef annotation = data->getAsCString();
                  LLVM_DEBUG(dbgs() << PASS_PREFIX "Annotation from"; CI->print(dbgs());
                             dbgs() << " => " << annotation << "\n");

                  // If the annotation does not start with pipeline return
                  if(!annotation.consume_front("pipeline"))
                     continue;

                  unsigned int II = 0;
                  if(annotation.consume_front(";II="))
                  {
                     if(annotation.getAsInteger(10, II))
                     {
                        REPORT_FATAL_ERROR_WITH_INFO("It was not possible to parse the integer after II=");
                     }
                  }

                  LLVM_DEBUG(dbgs() << "  Parsed II = " << II << "\n");
                  Loop* L = LI.getLoopFor(&BB);
                  if(!L)
                  {
                     REPORT_FATAL_ERROR_WITH_INFO("Cannot bind pipeline annotation to loop: loop not found");
                     continue;
                  }

                  bindPipelineHint(L, II);
                  changed = true;
                  toErase.push_back(CI);
               }
            }
         }
         for(Instruction* I : toErase)
         {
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
