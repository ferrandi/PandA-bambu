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
 * @file DFConstArgPass.cpp
 * @brief Propagation of constant arguments into the dataflow modules.
 *
 * @author Francesco Bazzano <francesco.bazzano@mail.polimi.it>
 *
 */
#ifndef NDEBUG
#define NDEBUG
#endif

#include "DFConstArgPass.hpp"

#if LLVM_VERSION_MAJOR >= 13
#include "ArrPart.hpp"
#include "TransformRemarks.hpp"

#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Operator.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/Cloning.h"

#include "debug_print.hpp"

#include <cerrno>
#include <cstdlib>
#include <map>
#include <pugixml.hpp>
#include <string>
#include <vector>

#define CREATE_FATAL_REPORT(msg) (llvm::Twine(msg) + " (" + __func__ + ":" + llvm::Twine(__LINE__) + ")")
#define REPORT_FATAL_ERROR_WITH_REPORT(msg)         \
   do                                               \
   {                                                \
      report_fatal_error(CREATE_FATAL_REPORT(msg)); \
   } while(false)

using namespace llvm;

namespace
{
   // True if the memory reached through V is only read. Only what hls4ml generates for weights and biases is
   // recognized: loads, address computations, the partition marker and the pointer passed down to a defined
   // function. Anything else gives false, which only means that the argument is not propagated.
   bool onlyRead(const Value* V)
   {
      SmallVector<const Value*, 16> worklist{V};
      SmallPtrSet<const Value*, 16> visited{V};
      while(!worklist.empty())
      {
         for(const auto& U : worklist.pop_back_val()->uses())
         {
            const auto* user = U.getUser();
            const Value* next = nullptr;
            if(isa<LoadInst>(user))
            {
               continue;
            }
            // instructions and constant expressions alike
            if(isa<GEPOperator>(user) || isa<BitCastOperator>(user))
            {
               next = user;
            }
            else if(const auto* CB = dyn_cast<CallBase>(user); CB && CB->isArgOperand(&U))
            {
               const auto* callee = CB->getCalledFunction();
               const auto arg_i = CB->getArgOperandNo(&U);
               // The ARRAY_PARTITION marker only tells CSROA how to split the array, it does not access it.
               if(callee && callee->getName() == BAMBU_CSROA_PARTITION_FUN_NAME)
               {
                  continue;
               }
               if(callee && !callee->isDeclaration() && arg_i < callee->arg_size())
               {
                  next = callee->getArg(arg_i);
               }
            }
            if(!next)
            {
               return false;
            }
            if(visited.insert(next).second)
            {
               worklist.push_back(next);
            }
         }
      }
      return true;
   }

   bool isEligible(Constant* C)
   {
      if(isa<ConstantInt>(C) || isa<ConstantFP>(C))
      {
         return true;
      }
      if(!C->getType()->isPointerTy() || isa<ConstantPointerNull>(C) || isa<UndefValue>(C))
      {
         return false;
      }
      const auto* GV = dyn_cast<GlobalVariable>(getUnderlyingObject(C));
      if(!GV || !GV->hasDefinitiveInitializer())
      {
         return false;
      }
      if(GV->isConstant())
      {
         return true;
      }
      return GV->hasLocalLinkage() && onlyRead(GV);
   }

   // The index attribute of a parameter in architecture.xml, or `invalid` when it is missing or is not a decimal
   // integer: pugixml's as_uint() reads "bad" as 0.
   unsigned parseIndex(const pugi::xml_attribute& attr, unsigned invalid)
   {
      const std::string text = attr.value();
      if(text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
      {
         return invalid;
      }
      errno = 0;
      const auto value = std::strtoul(text.c_str(), nullptr, 10);
      if(errno == ERANGE || value >= invalid)
      {
         return invalid;
      }
      return static_cast<unsigned>(value);
   }

   // allocsize names its arguments by position. Renumbered for the signature without the removed arguments; an
   // invalid attribute (to be dropped, it is only a hint) when it names one of them.
   Attribute remapAllocSize(LLVMContext& C, const Attribute& A, ArrayRef<unsigned> removed)
   {
      auto args = A.getAllocSizeArgs();
      bool valid = true;
      const auto remap = [&](unsigned i) {
         valid &= !llvm::is_contained(removed, i);
         return i - static_cast<unsigned>(llvm::count_if(removed, [&](unsigned r) { return r < i; }));
      };
      const auto elem_size = remap(args.first);
      if(args.second)
      {
         args.second = remap(*args.second);
      }
      return valid ? Attribute::getWithAllocSizeArgs(C, elem_size, args.second) : Attribute();
   }

   // The function attributes of a call or of a function after the removal of the arguments.
   AttributeSet remapFnAttrs(LLVMContext& C, AttributeSet attrs, ArrayRef<unsigned> removed)
   {
      if(!attrs.hasAttribute(Attribute::AllocSize))
      {
         return attrs;
      }
      const auto A = remapAllocSize(C, attrs.getAttribute(Attribute::AllocSize), removed);
      attrs = attrs.removeAttribute(C, Attribute::AllocSize);
      return A.isValid() ? attrs.addAttributes(C, AttributeSet::get(C, ArrayRef<Attribute>(A))) : attrs;
   }

   bool isMustTail(const CallBase* CB)
   {
      const auto* CI = dyn_cast<CallInst>(CB);
      return CI && CI->isMustTailCall();
   }

   constexpr const char* remarkPass = "dataflow-constant-arguments";

   /// The arguments of F that every direct call passes the same eligible constant: the ones the pass would remove.
   SmallVector<unsigned, 4> constantArguments(Function& F)
   {
      SmallVector<CallBase*, 8> calls;
      for(auto& U : F.uses())
      {
         if(auto* CB = dyn_cast<CallBase>(U.getUser());
            CB && CB->isCallee(&U) && CB->getFunctionType() == F.getFunctionType())
         {
            calls.push_back(CB);
         }
      }
      SmallVector<unsigned, 4> args;
      if(calls.empty())
      {
         return args;
      }
      for(auto& arg : F.args())
      {
         if(arg.use_empty() || arg.hasPassPointeeByValueCopyAttr() || arg.hasStructRetAttr())
         {
            continue;
         }
         auto* C = dyn_cast<Constant>(calls.front()->getArgOperand(arg.getArgNo()));
         if(C && isEligible(C) &&
            llvm::all_of(calls, [&](const CallBase* CB) { return CB->getArgOperand(arg.getArgNo()) == C; }))
         {
            args.push_back(arg.getArgNo());
         }
      }
      return args;
   }

   /// The remark about a dataflow module whose signature is kept although some arguments are always the same
   /// constant.
   void remarkKeptSignature(Function& F, const std::string& why)
   {
      const auto args = constantArguments(F);
      if(args.empty())
      {
         return;
      }
      std::string names;
      for(const auto i : args)
      {
         names += (names.empty() ? "" : ", ") + transform_remarks::objectName(*F.getArg(i));
      }
      transform_remarks::emit(remarkPass, &F, nullptr,
                              "the constants always passed to " + names +
                                  " are not moved into the dataflow module: " + why);
   }

   /// The remark about an argument that is not replaced by the constant passed to it.
   void remarkKeptArgument(Function& F, const Argument& arg, ArrayRef<CallBase*> calls)
   {
      const auto i = arg.getArgNo();
      auto* C = dyn_cast<Constant>(calls.front()->getArgOperand(i));
      const auto same = C && llvm::all_of(calls, [&](const CallBase* CB) { return CB->getArgOperand(i) == C; });
      const auto what = "the value of " + transform_remarks::objectName(arg) + " is not moved into the dataflow module";
      if(!same)
      {
         // Only when some call passes an eligible constant: a channel or a state is never a constant.
         if(llvm::any_of(calls, [&](const CallBase* CB) {
               auto* K = dyn_cast<Constant>(CB->getArgOperand(i));
               return K && isEligible(K);
            }))
         {
            transform_remarks::emit(remarkPass, &F, nullptr,
                                    what + ": the calls pass different values; a module of its own per value would "
                                           "let each one fold it");
         }
         return;
      }
      // The same array every time, which the module may write.
      const auto* GV = dyn_cast<GlobalVariable>(getUnderlyingObject(C));
      if(GV && GV->getValueType()->isArrayTy() && !isEligible(C))
      {
         // The causes in the order isEligible checks them.
         std::string why;
         if(!GV->hasDefinitiveInitializer())
         {
            why = "its contents are not known in this module (an external declaration, or an initializer that the "
                  "link may replace)";
         }
         else if(!GV->hasLocalLinkage())
         {
            why = "it is not constant and is visible outside this module (external linkage, as with "
                  "--expose-globals), so another file may write it; declare it const, or static, if it never changes";
         }
         else
         {
            why = "it is not constant: it is written, or its address reaches a function without a body; declare it "
                  "const if it never changes";
         }
         transform_remarks::emit(remarkPass, &F, nullptr,
                                 what + ": every call passes " + transform_remarks::objectName(*GV) + ", but " + why);
      }
   }
} // namespace

namespace llvm
{
   bool DFConstArgPass::isTop(const Function& F) const
   {
      SmallVector<StringRef, 4> tops;
      StringRef(topFnNames).split(tops, ',', -1, false);
      const auto name = F.getName();
      const auto demangled = getDemangled(name.str());
      return llvm::any_of(tops, [&](StringRef top) { return top == name || top == demangled; });
   }

   PreservedAnalyses DFConstArgPass::run(Module& M, ModuleAnalysisManager&)
   {
      pugi::xml_document doc;
      if(!loadXMLModule(doc, outdirName))
      {
         return PreservedAnalyses::all();
      }

      struct BundleInfo
      {
         int usage_count = 0;
         pugi::xml_node node;
      };

      struct FunctionInfo
      {
         Function* F;
         std::map<std::string, BundleInfo> bundle_count;
         std::vector<pugi::xml_node> parameters;
         // Why the architecture.xml entry does not match the IR signature, empty when it does.
         std::string mismatch;
      };

      // Same roots as topfname: every dataflow top or module, but the top functions themselves.
      std::vector<FunctionInfo> dataflow_functions;

      for(auto& f : doc.child("module").children("function"))
      {
         const auto is_dataflow = !f.attribute("dataflow_top").empty() || !f.attribute("dataflow_module").empty();
         auto* F = M.getFunction(f.attribute("symbol").value());
         if(is_dataflow && F && !F->isDeclaration() && !isTop(*F) &&
            !llvm::any_of(dataflow_functions, [&](const FunctionInfo& info) { return info.F == F; }))
         {
            // In a file compiled on its own and linked afterwards, the calls of the other files are not visible:
            // they would keep the old signature. Only a module with local linkage has all its calls here.
            if(partialModule && !F->hasLocalLinkage())
            {
               if(remarks && transform_remarks::enabled())
               {
                  remarkKeptSignature(*F, "the module can be called from the other files linked with this one; "
                                          "compile them together or give it internal linkage");
               }
               LLVM_DEBUG(dbgs() << "[DFConstArgProp] Dataflow module " << F->getName()
                                 << " skipped: it can be called from the other files linked with this one\n");
               continue;
            }
            FunctionInfo f_info = {F, std::map<std::string, BundleInfo>(), std::vector<pugi::xml_node>(), ""};

            for(auto bundle : f.child("bundles").children("bundle"))
            {
               f_info.bundle_count[bundle.attribute("name").value()] = {0, bundle};
            }

            const auto xml_params = f.child("parameters").children("parameter");
            const auto n_params = static_cast<unsigned>(std::distance(xml_params.begin(), xml_params.end()));

            // Checked only if the module loses an argument: the IR signature can legitimately differ from the
            // source one (a struct passed by value), and that is diagnosed later by the frontend.
            if(n_params != F->arg_size())
               f_info.mismatch = "it lists " + std::to_string(n_params) + " parameters, the function has " +
                                 std::to_string(F->arg_size()) + " arguments in the IR";

            f_info.parameters.resize(n_params);

            for(auto param : xml_params)
            {
               const auto index = parseIndex(param.attribute("index"), n_params);

               if(index >= n_params || !f_info.parameters[index].empty())
               {
                  if(f_info.mismatch.empty())
                     f_info.mismatch = "parameter index '" + std::string(param.attribute("index").value()) +
                                       "' is missing, not a number, out of range or repeated";
                  break;
               }

               f_info.bundle_count[param.attribute("bundle").value()].usage_count++;
               f_info.parameters[index] = param;
            }

            dataflow_functions.push_back(f_info);
         }
      }

      // Repeated until nothing changes, so that a constant propagated into a dataflow top reaches the
      // modules it calls in turn.
      bool changed = false;
      bool changed_any = false;
      do
      {
         changed_any = false;
         // By reference: F is replaced by the new function without the propagated arguments.
         for(auto& f_info : dataflow_functions)
         {
            auto*& F = f_info.F;
            const auto remark = remarks && transform_remarks::enabled();
            if(F->hasAddressTaken())
            {
               if(remark)
               {
                  remarkKeptSignature(*F, "its address is taken, so not all of its calls are known");
               }
               continue;
            }
            std::vector<CallBase*> calls;
            auto same_type = true;
            // A recursive call would be cloned into the new function still calling F, which is then erased. A
            // musttail call requires the caller and the callee to have the same parameters, so neither a
            // musttail call to F nor one inside F survives a change of the signature of F.
            auto keep_signature = false;
            for(auto& U : F->uses())
            {
               if(auto* CB = dyn_cast<CallBase>(U.getUser()); CB && CB->isCallee(&U))
               {
                  calls.push_back(CB);
                  same_type &= CB->getFunctionType() == F->getFunctionType();
                  keep_signature |= CB->getFunction() == F || isMustTail(CB);
               }
            }
            if(calls.empty() || !same_type || keep_signature)
            {
               if(remark && !calls.empty())
               {
                  remarkKeptSignature(*F, !same_type ? "a call uses another function type" :
                                                       "it is called recursively or by a musttail call");
               }
               continue;
            }
            if(llvm::any_of(instructions(*F), [](const Instruction& I) {
                  const auto* CB = dyn_cast<CallBase>(&I);
                  return CB && isMustTail(CB);
               }))
            {
               if(remark)
               {
                  remarkKeptSignature(*F, "it makes a musttail call");
               }
               continue;
            }

            SmallVector<Type*, 8> params;
            SmallVector<unsigned, 8> removed_args;
            SmallVector<Constant*, 8> removed_values;

            for(auto& arg : F->args())
            {
               if(arg.use_empty() || arg.hasPassPointeeByValueCopyAttr() || arg.hasStructRetAttr())
               {
                  params.push_back(arg.getType());
                  continue;
               }
               const auto arg_i = arg.getArgNo();
               auto* C = dyn_cast<Constant>(calls.front()->getArgOperand(arg_i));
               const auto same_constant =
                   C && llvm::all_of(calls, [&](const CallBase* CB) { return CB->getArgOperand(arg_i) == C; });
               if(!same_constant || !isEligible(C))
               {
                  if(remark)
                  {
                     remarkKeptArgument(*F, arg, calls);
                  }
                  params.push_back(arg.getType());
                  continue;
               }

               removed_args.push_back(arg_i);
               removed_values.push_back(C);
            }

            if(removed_args.empty())
               continue;

            // A wrong architecture.xml is a user error, so no crash report.
            if(!f_info.mismatch.empty())
               report_fatal_error(Twine("cannot remove the constant arguments of dataflow module '") +
                                      getDemangled(F->getName().str()) + "': its entry in architecture.xml does not " +
                                      "match the function, " + f_info.mismatch,
                                  false);

            for(unsigned j = 0; j < removed_args.size(); ++j)
            {
               const auto arg_i = removed_args[j];
               auto* C = removed_values[j];
               LLVM_DEBUG(dbgs() << "[DFConstArgProp] Argument " << arg_i << " of dataflow module " << F->getName()
                                 << " propagated: " << *C << "\n");

               F->getArg(arg_i)->replaceAllUsesWith(C);

               auto param_node = f_info.parameters[arg_i];
               const std::string bundle_name = param_node.attribute("bundle").value();
               auto& bundle_info = f_info.bundle_count[bundle_name];

               if(!param_node.parent().remove_child(param_node))
                  REPORT_FATAL_ERROR_WITH_REPORT(Twine("Parameter ") + Twine(arg_i) + " of " + F->getName() +
                                                 " not found in architecture.xml");
               if(--bundle_info.usage_count == 0 &&
                  std::string(bundle_info.node.attribute("global").as_string()) != "1")
               {
                  if(!bundle_info.node.parent().remove_child(bundle_info.node))
                     REPORT_FATAL_ERROR_WITH_REPORT(Twine("Bundle ") + bundle_name + " of " + F->getName() +
                                                    " not found in architecture.xml");
                  LLVM_DEBUG(dbgs() << "[DFConstArgProp] Bundle " << bundle_name << " of dataflow module "
                                    << F->getName() << " removed: no parameter uses it\n");
               }
            }

            changed_any = true;

            // New function without the propagated arguments. Until F is erased the name is taken, so LLVM gives
            // NewF a temporary unique name; NewF takes the name of F below.
            FunctionType* FTy = FunctionType::get(F->getReturnType(), params, F->isVarArg());
            Function* NewF = Function::Create(FTy, F->getLinkage(), F->getAddressSpace(), F->getName());

            // Right before F, as DeadArgumentElimination does, so the order of the functions does not change.
            M.getFunctionList().insert(F->getIterator(), NewF);

            // Every argument of F must be in VMap: the kept ones go to the new arguments, the removed ones (which
            // no longer have uses) to poison.
            ValueToValueMapTy VMap;
            auto new_arg = NewF->arg_begin();
            unsigned new_index = 0;
            for(unsigned i = 0; i < F->arg_size(); ++i)
            {
               if(llvm::is_contained(removed_args, i))
               {
                  VMap[F->getArg(i)] = PoisonValue::get(F->getArg(i)->getType());
               }
               else
               {
                  F->getArg(i)->addAttr(
                      llvm::Attribute::get(M.getContext(), "bambu.orig_index", std::to_string(new_index)));
                  f_info.parameters[i].attribute("index").set_value(new_index);

                  // On the opt path (.ll/.bc input) the tracking pass runs after CSROA, so the name is not set yet.
                  if(!F->getAttributes().getParamAttr(i, "bambu.orig_name").isStringAttribute())
                  {
                     std::string name = f_info.parameters[i].attribute("name").value();
                     if(name.empty())
                        name = f_info.parameters[i].attribute("port").value();
                     F->getArg(i)->addAttr(llvm::Attribute::get(M.getContext(), "bambu.orig_name", name));
                  }
                  new_arg->setName(F->getArg(i)->getName());
                  VMap[F->getArg(i)] = new_arg++;
                  ++new_index;
               }
            }
            SmallVector<ReturnInst*, 8> returns;
            CloneFunctionInto(NewF, F, VMap, CloneFunctionChangeType::LocalChangesOnly, returns);
            if(NewF->hasFnAttribute(Attribute::AllocSize))
            {
               const auto A = remapAllocSize(M.getContext(), NewF->getFnAttribute(Attribute::AllocSize), removed_args);
               NewF->removeFnAttr(Attribute::AllocSize);
               if(A.isValid())
               {
                  NewF->addFnAttr(A);
               }
            }

            // Every call to F becomes a call to NewF without the removed arguments.
            for(auto* CB : calls)
            {
               const auto PAL = CB->getAttributes();
               SmallVector<Value*, 8> args;
               SmallVector<AttributeSet, 8> arg_attrs;
               for(unsigned i = 0; i < CB->arg_size(); ++i)
               {
                  if(llvm::is_contained(removed_args, i))
                  {
                     continue;
                  }
                  args.push_back(CB->getArgOperand(i));
#if LLVM_VERSION_MAJOR >= 14
                  arg_attrs.push_back(PAL.getParamAttrs(i));
#else
                  arg_attrs.push_back(PAL.getParamAttributes(i));
#endif
               }
               SmallVector<OperandBundleDef, 1> bundles;
               CB->getOperandBundlesAsDefs(bundles);

               IRBuilder<> B(CB);
               CallBase* NewCB;
               if(auto* II = dyn_cast<InvokeInst>(CB))
               {
                  NewCB = B.CreateInvoke(NewF, II->getNormalDest(), II->getUnwindDest(), args, bundles);
               }
               else
               {
                  auto* CI = B.CreateCall(NewF, args, bundles);
                  CI->setTailCallKind(cast<CallInst>(CB)->getTailCallKind());
                  NewCB = CI;
               }
               NewCB->setCallingConv(CB->getCallingConv());
#if LLVM_VERSION_MAJOR >= 14
               NewCB->setAttributes(AttributeList::get(M.getContext(),
                                                       remapFnAttrs(M.getContext(), PAL.getFnAttrs(), removed_args),
                                                       PAL.getRetAttrs(), arg_attrs));
#else
               NewCB->setAttributes(
                   AttributeList::get(M.getContext(), remapFnAttrs(M.getContext(), PAL.getFnAttributes(), removed_args),
                                      PAL.getRetAttributes(), arg_attrs));
#endif
               NewCB->setDebugLoc(CB->getDebugLoc());
               NewCB->copyMetadata(*CB, {LLVMContext::MD_prof, LLVMContext::MD_dbg});
               NewCB->takeName(CB);
               CB->replaceAllUsesWith(NewCB);
               CB->eraseFromParent();
            }

            // NewF replaces F under the same name.
            NewF->takeName(F);
            F->eraseFromParent();
            F = NewF;

            std::vector<pugi::xml_node> kept_params;
            for(unsigned i = 0; i < f_info.parameters.size(); ++i)
               if(!llvm::is_contained(removed_args, i))
                  kept_params.push_back(f_info.parameters[i]);
            f_info.parameters = std::move(kept_params);
         }
         changed |= changed_any;
      } while(changed_any);

      if(changed)
      {
         LLVM_DEBUG(dbgs() << "[DFConstArgProp] Saving the new architecture.xml\n");
         const auto arch_filename = outdirName + "/architecture.xml";
         if(!doc.save_file(arch_filename.c_str(), "  ", pugi::format_indent | pugi::format_no_empty_element_tags))
            REPORT_FATAL_ERROR_WITH_REPORT(Twine("Cannot save ") + arch_filename);
      }

      return changed ? PreservedAnalyses::none() : PreservedAnalyses::all();
   }
} // namespace llvm
#endif
