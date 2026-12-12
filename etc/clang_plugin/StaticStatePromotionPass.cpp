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
 * @file StaticStatePromotionPass.cpp
 * @brief Promotion to registers of the internal static scalars accessed in an innermost loop.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#include "StaticStatePromotionPass.hpp"

#if LLVM_VERSION_MAJOR >= 13
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Operator.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/SSAUpdater.h"

#include <vector>

using namespace llvm;

static cl::opt<bool> StaticStatePromotion("panda-static-state-promotion", cl::init(true),
                                          cl::desc("Promote the internal static scalars of innermost loops to "
                                                   "registers (StaticStatePromotionPass)"));
static cl::opt<bool> StaticStateReport("panda-static-state-report", cl::init(false),
                                       cl::desc("Report the statics promoted by StaticStatePromotionPass"));

namespace
{
   /// The loads and stores of a static, all of the same scalar type, at the start of the object.
   struct StaticAccesses
   {
      Type* type = nullptr;
      std::vector<Instruction*> accesses;
   };

   /// Collects the loads and stores of F that access G at offset 0, directly or through zero-offset GEPs and
   /// bitcasts (the singleton wrappers of the banks of a partitioned array, the casts of typed pointers). False when
   /// another user can take its address or when an access is of another type, volatile or atomic.
   bool collectAccesses(Value& V, Function& F, StaticAccesses& info)
   {
      for(auto& U : V.uses())
      {
         const auto user = U.getUser();
         if(const auto I = dyn_cast<Instruction>(user); I && I->getFunction() != &F)
         {
            return false;
         }
         Type* type = nullptr;
         if(const auto LI = dyn_cast<LoadInst>(user))
         {
            if(!LI->isSimple())
            {
               return false;
            }
            type = LI->getType();
            info.accesses.push_back(LI);
         }
         else if(const auto SI = dyn_cast<StoreInst>(user))
         {
            if(!SI->isSimple() || U.getOperandNo() != SI->getPointerOperandIndex())
            {
               return false;
            }
            type = SI->getValueOperand()->getType();
            info.accesses.push_back(SI);
         }
         else if(const auto GEP = dyn_cast<GEPOperator>(user))
         {
            if(GEP->getPointerOperand() != &V || !GEP->hasAllZeroIndices() || !collectAccesses(*GEP, F, info))
            {
               return false;
            }
            continue;
         }
         else if(isa<BitCastOperator>(user))
         {
            if(!collectAccesses(*user, F, info))
            {
               return false;
            }
            continue;
         }
         else
         {
            return false;
         }
         if(info.type && info.type != type)
         {
            return false;
         }
         info.type = type;
      }
      return true;
   }

   /// The accesses of G when it is an internal static of F whose address is never taken, accessed at offset 0 as one
   /// integer, floating point or pointer value. The value may be smaller than the object: the padding of an
   /// [1 x {i18}] bank read as i18, or a wider static read as a narrower type. The bytes past it are never
   /// accessed, since no other access and no pointer reach them.
   bool collectStatic(GlobalVariable& G, Function& F, StaticAccesses& info)
   {
      info = StaticAccesses();
      G.removeDeadConstantUsers();
      if(!collectAccesses(G, F, info) || !info.type)
      {
         return false;
      }
      const auto T = info.type;
      if(!T->isIntegerTy() && !T->isFloatingPointTy() && !T->isPointerTy())
      {
         return false;
      }
      const auto& DL = F.getParent()->getDataLayout();
      return G.getValueType()->isSized() && DL.getTypeStoreSize(T) <= DL.getTypeStoreSize(G.getValueType());
   }

   /// The internal statics of F that can be kept in registers, in the order of the module.
   MapVector<GlobalVariable*, StaticAccesses> collectCandidates(Function& F)
   {
      MapVector<GlobalVariable*, StaticAccesses> candidates;
      for(auto& G : F.getParent()->globals())
      {
         if(!G.hasLocalLinkage() || G.isConstant() || G.isThreadLocal() || G.isExternallyInitialized() ||
            G.hasSection())
         {
            continue;
         }
         StaticAccesses info;
         if(collectStatic(G, F, info))
         {
            candidates.insert({&G, std::move(info)});
         }
      }
      return candidates;
   }

   /// A call that cannot touch a global whose address is never taken: no memory, or only the memory of its pointer
   /// arguments or memory not visible to the module. It must not unwind either, or the loop would be left without
   /// the write-back of the statics. A function with a body, or a call through a pointer, may also take a lock with
   /// atomics on its argument (memory(argmem: readwrite) says nothing about it): it must be known not to synchronize
   /// with another thread (nosync). The declarations, the channel seams and the intrinsics among them, are accepted.
   bool callCannotReachStatics(const CallBase& CB)
   {
      // The array partitioning requests of the locals of the loop body: markers that CSROA removes, never executed.
      if(const auto callee = CB.getCalledFunction(); callee && callee->getName() == "__bambu_csroa_partition__")
      {
         return true;
      }
      if(!CB.doesNotThrow())
      {
         return false;
      }
      if(CB.isInlineAsm())
      {
         return CB.doesNotAccessMemory();
      }
      if(const auto callee = CB.getCalledFunction();
         (!callee || !callee->isDeclaration()) && !CB.hasFnAttr(Attribute::NoSync))
      {
         return false;
      }
      return CB.doesNotAccessMemory() || CB.onlyAccessesArgMemory() || CB.onlyAccessesInaccessibleMemory() ||
             CB.onlyAccessesInaccessibleMemOrArgMem();
   }

   bool isPromotableLoop(const Loop& L)
   {
      if(!L.isInnermost() || !L.getLoopPreheader() || !L.hasDedicatedExits())
      {
         return false;
      }
      SmallVector<BasicBlock*, 4> exits;
      L.getUniqueExitBlocks(exits);
      if(exits.empty())
      {
         return false;
      }
      for(const auto BB : exits)
      {
         if(BB->isEHPad())
         {
            return false;
         }
      }
      for(const auto BB : L.blocks())
      {
         for(const auto& I : *BB)
         {
            // A fence or an atomic access synchronizes with another thread that may run this function: the accesses
            // to the statics must stay where they are, between the acquire and the release, and an exit that did not
            // store must not store.
            if(I.isAtomic())
            {
               return false;
            }
            if(const auto CB = dyn_cast<CallBase>(&I))
            {
               if(!callCannotReachStatics(*CB))
               {
                  return false;
               }
            }
         }
      }
      return true;
   }

   /// Rewrites the loads and stores of the loop on the values, then stores the value live at each exit.
   class StaticPromoter : public LoadAndStorePromoter
   {
      Value& address;
      SSAUpdater& SSA;
      const SmallVectorImpl<BasicBlock*>& exits;
      MaybeAlign alignment;

    public:
      StaticPromoter(ArrayRef<const Instruction*> Insts, SSAUpdater& S, Value& address, StringRef name,
                     const SmallVectorImpl<BasicBlock*>& exits, MaybeAlign alignment)
          : LoadAndStorePromoter(Insts, S, name), address(address), SSA(S), exits(exits), alignment(alignment)
      {
      }

      void doExtraRewritesBeforeFinalDeletion() override
      {
         for(const auto BB : exits)
         {
            const auto live_out = SSA.GetValueInMiddleOfBlock(BB);
            IRBuilder<> B(BB, BB->getFirstInsertionPt());
            B.CreateAlignedStore(live_out, &address, alignment);
         }
      }
   };

   bool promoteInLoop(Loop& L, GlobalVariable& G, const StaticAccesses& info)
   {
      SmallVector<Instruction*, 16> in_loop;
      bool has_store = false;
      for(const auto I : info.accesses)
      {
         if(L.contains(I))
         {
            in_loop.push_back(I);
            has_store |= isa<StoreInst>(I);
         }
      }
      if(!has_store)
      {
         return false;
      }
      SmallVector<BasicBlock*, 4> exits;
      L.getUniqueExitBlocks(exits);
      const auto preheader = L.getLoopPreheader();
      IRBuilder<> B(preheader->getTerminator());
      // The whole object, as the type of its accesses (a no-op with opaque pointers).
      const auto address = B.CreatePointerCast(&G, PointerType::get(info.type, G.getAddressSpace()));
      // The load before the loop and the stores on its exits always run, unlike an access of the loop that may sit
      // on a branch: take the alignment of the object, not the one an access claims.
      const MaybeAlign alignment = G.getPointerAlignment(preheader->getModule()->getDataLayout());

      SSAUpdater SSA;
      SmallVector<const Instruction*, 16> const_in_loop(in_loop.begin(), in_loop.end());
      StaticPromoter promoter(const_in_loop, SSA, *address, G.getName(), exits, alignment);
      const auto initial = B.CreateAlignedLoad(info.type, address, alignment, G.getName() + ".promoted");
      SSA.AddAvailableValue(preheader, initial);
      promoter.run(in_loop);
      if(StaticStateReport)
      {
         errs() << "static-state-promotion: " << G.getName() << " in " << preheader->getParent()->getName()
                << ", loop " << L.getHeader()->getName() << ": " << in_loop.size() << " accesses, " << exits.size()
                << " exits\n";
      }
      return true;
   }
} // namespace

PreservedAnalyses StaticStatePromotionPass::run(Function& F, FunctionAnalysisManager& AM)
{
   if(!StaticStatePromotion || F.isDeclaration())
   {
      return PreservedAnalyses::all();
   }
   auto candidates = collectCandidates(F);
   if(candidates.empty())
   {
      return PreservedAnalyses::all();
   }
   auto& LI = AM.getResult<LoopAnalysis>(F);
   bool changed = false;
   for(const auto L : LI.getLoopsInPreorder())
   {
      if(!isPromotableLoop(*L))
      {
         continue;
      }
      for(auto& [G, info] : candidates)
      {
         if(info.type && promoteInLoop(*L, *G, info))
         {
            changed = true;
            // The accesses of the loop are gone, the preheader load and the exit stores are new.
            if(!collectStatic(*G, F, info))
            {
               info.type = nullptr;
            }
         }
      }
   }
   if(!changed)
   {
      return PreservedAnalyses::all();
   }
   PreservedAnalyses PA;
   PA.preserveSet<CFGAnalyses>();
   PA.preserve<LoopAnalysis>();
   return PA;
}
#endif
