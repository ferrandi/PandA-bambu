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
 * @file TransformRemarks.cpp
 * @brief Remarks on the transformations of the customSROA plugin that were tried and not applied.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#include "TransformRemarks.hpp"

#include "llvm/Config/llvm-config.h"

#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instructions.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdlib>
#include <cxxabi.h>
#include <set>

using namespace llvm;

static cl::opt<bool> TransformRemarks("panda-transform-remarks", cl::init(false),
                                      cl::desc("Explain on the error output why a transformation of the customSROA "
                                               "plugin was not applied (bambu sets it at verbosity 4 or higher)"));

namespace
{
   std::string demangle(StringRef name)
   {
      // A C name, such as f or x, would read as a builtin type.
      if(name.substr(0, 2) != "_Z")
      {
         return name.str();
      }
      int status = 0;
      const auto demangled = abi::__cxa_demangle(name.str().c_str(), nullptr, nullptr, &status);
      std::string result = status == 0 && demangled ? std::string(demangled) : name.str();
      std::free(demangled);
      return result;
   }

   /// The called operand of a call or an invoke, null for another user.
   const Value* calledValue(const User& U)
   {
#if LLVM_VERSION_MAJOR >= 11
      if(const auto CB = dyn_cast<CallBase>(&U))
      {
         return CB->getCalledOperand();
      }
#elif LLVM_VERSION_MAJOR >= 8
      if(const auto CB = dyn_cast<CallBase>(&U))
      {
         return CB->getCalledValue();
      }
#else
      if(const auto CI = dyn_cast<CallInst>(&U))
      {
         return CI->getCalledValue();
      }
      if(const auto II = dyn_cast<InvokeInst>(&U))
      {
         return II->getCalledValue();
      }
#endif
      return nullptr;
   }

   std::string location(const DILocation* loc)
   {
      if(!loc || loc->getLine() == 0)
      {
         return "";
      }
      std::string result;
      raw_string_ostream os(result);
      os << loc->getFilename() << ":" << loc->getLine();
      if(loc->getColumn())
      {
         os << ":" << loc->getColumn();
      }
      return os.str();
   }

   std::string location(const Function* F, const Instruction* at)
   {
      if(at)
      {
         if(const auto loc = location(at->getDebugLoc().get()); !loc.empty())
         {
            return loc;
         }
      }
      if(F)
      {
         if(const auto SP = F->getSubprogram(); SP && SP->getLine())
         {
            return SP->getFilename().str() + ":" + std::to_string(SP->getLine());
         }
      }
      return "";
   }

   void print(StringRef pass, const Function* F, const std::string& where, const Twine& message)
   {
      std::string line;
      raw_string_ostream os(line);
      if(!where.empty())
      {
         os << where << ": ";
      }
      os << "remark: " << pass << ": ";
      if(F)
      {
         os << "in function '" << transform_remarks::functionName(*F) << "': ";
      }
      os << message << "\n";
      // The passes may look at the same object several times (a pass run on each round, or once per caller).
      static std::set<std::string> printed;
      if(printed.insert(os.str()).second)
      {
         errs() << line;
      }
   }
} // namespace

namespace llvm
{
   namespace transform_remarks
   {
      bool enabled()
      {
         return TransformRemarks;
      }

      std::string functionName(const Function& F)
      {
         return demangle(F.getName());
      }

      std::string objectName(const Value& V)
      {
         if(const auto G = dyn_cast<GlobalVariable>(&V))
         {
            return "'" + demangle(G->getName()) + "'";
         }
         if(const auto A = dyn_cast<Argument>(&V))
         {
            return A->hasName() ? "parameter '" + A->getName().str() + "'" :
                                  "parameter " + std::to_string(A->getArgNo() + 1);
         }
         if(const auto AI = dyn_cast<AllocaInst>(&V))
         {
            if(AI->hasName())
            {
               return "local '" + AI->getName().str() + "'";
            }
            std::string type;
            raw_string_ostream os(type);
            AI->getAllocatedType()->print(os);
            return "a local object of type " + os.str();
         }
         if(V.hasName())
         {
            return "'" + V.getName().str() + "'";
         }
         return "an unnamed object";
      }

      const Instruction* firstInstruction(const Value& V)
      {
         if(const auto I = dyn_cast<Instruction>(&V))
         {
            return I;
         }
         for(const auto user : V.users())
         {
            if(isa<Instruction>(user) || isa<ConstantExpr>(user))
            {
               if(const auto I = firstInstruction(*user))
               {
                  return I;
               }
            }
         }
         return nullptr;
      }

      bool isWholeCopy(const User& U)
      {
         const auto called = calledValue(U);
         const auto callee = called ? dyn_cast<Function>(called->stripPointerCasts()) : nullptr;
         return callee && callee->isIntrinsic() && callee->getName().substr(0, 8) == "llvm.mem" &&
                (callee->getName().substr(0, 11) == "llvm.memcpy" ||
                 callee->getName().substr(0, 12) == "llvm.memmove" || callee->getName().substr(0, 11) == "llvm.memset");
      }

      std::string describeEscape(const User& U, const Value* pointer)
      {
         if(isWholeCopy(U))
         {
            return "it is copied or set as a whole (an assignment of the whole object, or memcpy/memset)";
         }
         if(const auto called = calledValue(U))
         {
            if(pointer && called == pointer)
            {
               return "it is called";
            }
            if(const auto callee = dyn_cast<Function>(called->stripPointerCasts()))
            {
               return "it is passed to '" + functionName(*callee) + "'";
            }
            return "it is passed to an indirect call";
         }
         if(const auto SI = dyn_cast<StoreInst>(&U))
         {
            if(!pointer || SI->getValueOperand() == pointer)
            {
               return "its address is stored to memory";
            }
            return "it is written through a volatile or atomic store";
         }
         if(isa<PtrToIntInst>(&U) ||
            (isa<ConstantExpr>(&U) && cast<ConstantExpr>(&U)->getOpcode() == Instruction::PtrToInt))
         {
            return "its address is converted to an integer";
         }
         if(isa<PHINode>(&U) || isa<SelectInst>(&U))
         {
            return "its address is merged with other pointers (a phi or a select)";
         }
         if(isa<CmpInst>(&U))
         {
            return "its address is compared";
         }
         if(const auto I = dyn_cast<Instruction>(&U))
         {
            return "its address is used by a '" + std::string(I->getOpcodeName()) + "' instruction";
         }
         if(isa<GlobalValue>(&U) || isa<ConstantAggregate>(&U))
         {
            return "its address is in the initializer of another global";
         }
         return "its address is used in a constant expression";
      }

      void emit(StringRef pass, const Function* F, const Instruction* at, const Twine& message)
      {
         print(pass, F, location(F, at), message);
      }

      void emitForGlobal(StringRef pass, const GlobalVariable& G, const Function* F, const Instruction* at,
                         const Twine& message)
      {
         auto where = location(F, at);
         if(where.empty())
         {
            SmallVector<DIGlobalVariableExpression*, 1> GVs;
            G.getDebugInfo(GVs);
            for(const auto GVE : GVs)
            {
               if(const auto DGV = GVE->getVariable(); DGV && DGV->getLine())
               {
                  where = DGV->getFilename().str() + ":" + std::to_string(DGV->getLine());
                  break;
               }
            }
         }
         print(pass, F, where, message);
      }

      void emitForLoop(StringRef pass, const Function* F, const Loop& L, const Twine& message)
      {
         auto where = location(L.getStartLoc().get());
         if(where.empty())
         {
            where = location(F, nullptr);
         }
         print(pass, F, where, message);
      }
   } // namespace transform_remarks
} // namespace llvm
