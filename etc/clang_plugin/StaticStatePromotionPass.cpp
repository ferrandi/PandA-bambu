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
 * @brief Promotion to registers of the internal static scalars accessed in a loop nest.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#include "StaticStatePromotionPass.hpp"

#if LLVM_VERSION_MAJOR >= 13
#include "ArrPart.hpp"
#include "plugin_includes.hpp"

#include "TransformRemarks.hpp"

#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Operator.h"
#include "llvm/IR/ValueHandle.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/SSAUpdater.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace llvm;

static cl::opt<bool> StaticStatePromotion("panda-static-state-promotion", cl::init(true),
                                          cl::desc("Promote the internal static scalars of loop nests to "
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

   /// Why a static or a loop was not promoted, for the remarks: a sentence and the instruction it is about.
   struct Rejection
   {
      std::string why;
      const Instruction* at = nullptr;

      /// Records the first reason (the one that decided) and returns false.
      bool fail(const Twine& reason, const User* where = nullptr)
      {
         if(why.empty())
         {
            why = reason.str();
            at = dyn_cast_or_null<Instruction>(where);
         }
         return false;
      }
   };

   std::string typeName(const Type* T)
   {
      std::string name;
      raw_string_ostream os(name);
      T->print(os);
      return os.str();
   }

   /// Collects the loads and stores of F that access G at offset 0, directly or through zero-offset GEPs and
   /// bitcasts (the singleton wrappers of the banks of a partitioned array, the casts of typed pointers). False when
   /// another user can take its address or when an access is of another type, volatile or atomic.
   bool collectAccesses(Value& V, Function& F, StaticAccesses& info, Rejection& rejection)
   {
      for(auto& U : V.uses())
      {
         const auto user = U.getUser();
         if(const auto I = dyn_cast<Instruction>(user); I && I->getFunction() != &F)
         {
            return rejection.fail("it is also accessed in function '" +
                                  transform_remarks::functionName(*I->getFunction()) +
                                  "'; only a static used by a single function is carried in a register");
         }
         Type* type = nullptr;
         if(const auto LI = dyn_cast<LoadInst>(user))
         {
            if(!LI->isSimple())
            {
               return rejection.fail("it has a volatile or atomic load", LI);
            }
            type = LI->getType();
            info.accesses.push_back(LI);
         }
         else if(const auto SI = dyn_cast<StoreInst>(user))
         {
            if(!SI->isSimple() || U.getOperandNo() != SI->getPointerOperandIndex())
            {
               return rejection.fail(transform_remarks::describeEscape(*SI, &V), SI);
            }
            type = SI->getValueOperand()->getType();
            info.accesses.push_back(SI);
         }
         else if(const auto GEP = dyn_cast<GEPOperator>(user))
         {
            if(GEP->getPointerOperand() != &V)
            {
               return rejection.fail(transform_remarks::describeEscape(*user, &V), user);
            }
            if(!GEP->hasAllZeroIndices())
            {
               return rejection.fail("it is accessed at an offset, as an element of an array or a field of a record: "
                                     "only a static accessed as one scalar value is carried in a register",
                                     user);
            }
            if(!collectAccesses(*GEP, F, info, rejection))
            {
               return false;
            }
            continue;
         }
         else if(isa<BitCastOperator>(user))
         {
            if(!collectAccesses(*user, F, info, rejection))
            {
               return false;
            }
            continue;
         }
         else
         {
            return rejection.fail(transform_remarks::describeEscape(*user, &V), user);
         }
         if(info.type && info.type != type)
         {
            return rejection.fail("it is accessed both as " + typeName(info.type) + " and as " + typeName(type), user);
         }
         info.type = type;
      }
      return true;
   }

   bool collectAccesses(Value& V, Function& F, StaticAccesses& info)
   {
      Rejection ignored;
      return collectAccesses(V, F, info, ignored);
   }

   /// The accesses of G when it is an internal static of F whose address is never taken, accessed at offset 0 as one
   /// integer, floating point or pointer value. The value may be smaller than the object: the padding of an
   /// [1 x {i18}] bank read as i18, or a wider static read as a narrower type. The bytes past it are never
   /// accessed, since no other access and no pointer reach them.
   bool collectStatic(GlobalVariable& G, Function& F, StaticAccesses& info, Rejection& rejection)
   {
      info = StaticAccesses();
      G.removeDeadConstantUsers();
      if(!collectAccesses(G, F, info, rejection) || !info.type)
      {
         return false;
      }
      const auto T = info.type;
      if(!T->isIntegerTy() && !T->isFloatingPointTy() && !T->isPointerTy())
      {
         return rejection.fail("it is accessed as " + typeName(T) +
                               ", not as an integer, floating point or pointer value");
      }
      const auto& DL = F.getParent()->getDataLayout();
      if(!(G.getValueType()->isSized() && DL.getTypeStoreSize(T) <= DL.getTypeStoreSize(G.getValueType())))
      {
         return rejection.fail("it is accessed as " + typeName(T) + ", larger than the object");
      }
      return true;
   }

   bool collectStatic(GlobalVariable& G, Function& F, StaticAccesses& info)
   {
      Rejection ignored;
      return collectStatic(G, F, info, ignored);
   }

   /// The globals collectCandidates considers.
   bool mayBeCandidate(const GlobalVariable& G)
   {
      return G.hasLocalLinkage() && !G.isConstant() && !G.isThreadLocal() && !G.isExternallyInitialized() &&
             !G.hasSection();
   }

   /// The internal statics of F that can be kept in registers, in the order of the module.
   MapVector<GlobalVariable*, StaticAccesses> collectCandidates(Function& F)
   {
      MapVector<GlobalVariable*, StaticAccesses> candidates;
      for(auto& G : F.getParent()->globals())
      {
         if(!mayBeCandidate(G))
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

   /// True when a user of a function only lists it in LLVM's bookkeeping globals (llvm.used, llvm.compiler.used,
   /// llvm.global.annotations), which call nothing.
   bool onlyInLLVMBookkeeping(const User* user)
   {
      if(const auto GV = dyn_cast<GlobalVariable>(user))
      {
         return GV->getName().substr(0, 5) == "llvm.";
      }
      if(!isa<Constant>(user) || isa<GlobalValue>(user) || user->user_empty())
      {
         return false;
      }
      return std::all_of(user->user_begin(), user->user_end(), [](const User* U) { return onlyInLLVMBookkeeping(U); });
   }

   /// True when fn is one of the top functions given to the CSROA plugin (-panda-TFN-csroa, a comma-separated list
   /// of names, demangled as for the array partitioning).
   bool isTopFunction(const Function& fn, const std::vector<std::string>& top_names)
   {
      if(top_names.empty())
      {
         return false;
      }
      const auto name = fn.getName().str();
      const auto demangled = getDemangled(name);
      return std::any_of(top_names.begin(), top_names.end(),
                         [&](const std::string& top) { return top == name || top == demangled; });
   }

   /// True when at most one invocation of F can run at a time, so that F has its statics to itself: F is a top
   /// function, which the hardware runs one invocation at a time (a caller in the module, a testbench main, is not
   /// hardware), or F has no caller in the module, or one call site, in a function that is itself so, and its address
   /// is never taken. Two call sites may be two processes of a dataflow region running at the same time, and a
   /// function whose address is taken may run on another thread. In a module linked with others afterwards, every
   /// function of the chain below the top must also be local: another file may call any other.
   bool runsAsOneInstance(const Function& F, bool partial_module, const std::vector<std::string>& top_names)
   {
      SmallPtrSet<const Function*, 8> visited;
      for(auto fn = &F; visited.insert(fn).second;)
      {
         if(isTopFunction(*fn, top_names))
         {
            return true;
         }
         if(partial_module && !fn->hasLocalLinkage())
         {
            return false;
         }
         const CallBase* site = nullptr;
         for(const auto& U : fn->uses())
         {
            if(onlyInLLVMBookkeeping(U.getUser()))
            {
               continue;
            }
            const auto CB = dyn_cast<CallBase>(U.getUser());
            if(!CB || !CB->isCallee(&U) || site)
            {
               return false;
            }
            site = CB;
         }
         if(!site)
         {
            return true;
         }
         fn = site->getFunction();
      }
      // A recursive call.
      return false;
   }

   /// A call that cannot let another thread see the statics between two accesses of the loop. A lock only touches
   /// its argument (memory(argmem: readwrite)), whether it is a function of the module or a declaration, so the call
   /// must be known not to synchronize (nosync), or not access memory at all. The exceptions are the intrinsics that
   /// only copy or mark memory, and the channel seams when the function runs as one instance (one_instance): the
   /// other end of a channel is then another process, which cannot access a static whose only users are in this
   /// function. Two instances of the function, instead, share the static and may synchronize through a channel.
   bool callCannotSynchronize(const CallBase& CB, bool one_instance)
   {
      if(CB.hasFnAttr(Attribute::NoSync) || CB.doesNotAccessMemory())
      {
         return true;
      }
      if(const auto II = dyn_cast<IntrinsicInst>(&CB))
      {
         return isa<MemIntrinsic>(II) || II->isLifetimeStartOrEnd() || isa<DbgInfoIntrinsic>(II);
      }
      return one_instance && bambu_ac_channel_primitives::classifyFunction(CB.getCalledFunction()) !=
                                 bambu_ac_channel_primitives::Op::None;
   }

   /// A call that cannot touch a global whose address is never taken: no memory, or only the memory of its pointer
   /// arguments or memory not visible to the module. It must not unwind either, or the loop would be left without
   /// the write-back of the statics, nor synchronize with another thread.
   std::string calleeName(const CallBase& CB)
   {
      const auto callee = CB.getCalledFunction();
      return callee ? "'" + transform_remarks::functionName(*callee) + "'" :
                      std::string("a function through a pointer");
   }

   bool callCannotReachStatics(const CallBase& CB, bool one_instance, Rejection& rejection)
   {
      // The array partitioning requests of the locals of the loop body: markers that CSROA removes, never executed.
      if(const auto callee = CB.getCalledFunction(); callee && callee->getName() == "__bambu_csroa_partition__")
      {
         return true;
      }
      static const char* hint = "; inline the call or move it out of the loop";
      if(!CB.doesNotThrow())
      {
         return rejection.fail("the loop calls " + calleeName(CB) +
                                   ", which may throw an exception and leave the loop without storing the static" +
                                   hint,
                               &CB);
      }
      if(CB.isInlineAsm())
      {
         return CB.doesNotAccessMemory() ||
                rejection.fail("the loop contains inline assembly that may access memory", &CB);
      }
      if(!callCannotSynchronize(CB, one_instance))
      {
         if(bambu_ac_channel_primitives::classifyFunction(CB.getCalledFunction()) !=
            bambu_ac_channel_primitives::Op::None)
         {
            return rejection.fail("the loop accesses a channel (" + calleeName(CB) +
                                      "), and the function may run as more than one instance, which may synchronize "
                                      "through the channel: it or a function that calls it has several call sites, "
                                      "has its address taken or is recursive, or, in a file compiled on its own, may "
                                      "be called from the other files",
                                  &CB);
         }
         return rejection.fail("the loop calls " + calleeName(CB) +
                                   ", which is not known to never synchronize with another thread (nosync)" + hint,
                               &CB);
      }
      return CB.doesNotAccessMemory() || CB.onlyAccessesArgMemory() || CB.onlyAccessesInaccessibleMemory() ||
             CB.onlyAccessesInaccessibleMemOrArgMem() ||
             rejection.fail("the loop calls " + calleeName(CB) + ", which may access the static" + hint, &CB);
   }

   /// A loop, with the loops nested in it, across which a static can be carried in registers.
   bool isPromotableLoop(const Loop& L, bool one_instance, Rejection& rejection)
   {
      if(!L.getLoopPreheader() || !L.hasDedicatedExits())
      {
         return rejection.fail("the control flow of the loop has no single entry block or no dedicated exit blocks");
      }
      SmallVector<BasicBlock*, 4> exits;
      L.getUniqueExitBlocks(exits);
      if(exits.empty())
      {
         return rejection.fail("the loop never exits, so there is no place to store the static back");
      }
      for(const auto BB : exits)
      {
         if(BB->isEHPad())
         {
            return rejection.fail("the loop exits through an exception handler", BB->getFirstNonPHI());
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
               return rejection.fail("the loop contains an atomic access or a fence, which synchronizes with "
                                     "another thread",
                                     &I);
            }
            if(const auto CB = dyn_cast<CallBase>(&I))
            {
               if(!callCannotReachStatics(*CB, one_instance, rejection))
               {
                  return false;
               }
            }
         }
      }
      return true;
   }

   bool isPromotableLoop(const Loop& L, bool one_instance)
   {
      Rejection ignored;
      return isPromotableLoop(L, one_instance, ignored);
   }

   /// The outermost loops of each nest that qualify (see run).
   SmallVector<Loop*, 8> promotableNests(LoopInfo& LI, bool one_instance)
   {
      SmallVector<Loop*, 8> worklist(LI.begin(), LI.end());
      SmallVector<Loop*, 8> nests;
      while(!worklist.empty())
      {
         const auto L = worklist.pop_back_val();
         if(isPromotableLoop(*L, one_instance))
         {
            nests.push_back(L);
         }
         else
         {
            worklist.append(L->begin(), L->end());
         }
      }
      return nests;
   }

   /// The stores of F to G inside a loop, whatever the address computation that leads to them.
   SmallVector<const StoreInst*, 4> storesInLoops(const Value& V, const Function& F, const LoopInfo& LI)
   {
      SmallVector<const StoreInst*, 4> stores;
      for(const auto& U : V.uses())
      {
         const auto user = U.getUser();
         if(const auto SI = dyn_cast<StoreInst>(user))
         {
            if(U.getOperandNo() == SI->getPointerOperandIndex() && SI->getFunction() == &F &&
               LI.getLoopFor(SI->getParent()))
            {
               stores.push_back(SI);
            }
         }
         else if(isa<GEPOperator>(user) || isa<BitCastOperator>(user))
         {
            stores.append(storesInLoops(*user, F, LI));
         }
      }
      return stores;
   }

   /// The remarks about the statics of F written in a loop that stay in memory: why the static does not qualify, or
   /// why no loop around the store does. The same checks as the promotion, which they do not change.
   void remarkMissedPromotions(Function& F, LoopInfo& LI, const MapVector<GlobalVariable*, StaticAccesses>& candidates,
                               bool one_instance)
   {
      if(LI.empty())
      {
         return;
      }
      static const char* pass = "static-state-promotion";
      const auto nests = promotableNests(LI, one_instance);
      for(auto& G : F.getParent()->globals())
      {
         if(!mayBeCandidate(G))
         {
            continue;
         }
         const auto stores = storesInLoops(G, F, LI);
         if(stores.empty())
         {
            continue;
         }
         const auto name = transform_remarks::objectName(G);
         if(!candidates.count(&G))
         {
            StaticAccesses info;
            Rejection rejection;
            collectStatic(G, F, info, rejection);
            if(!rejection.why.empty())
            {
               // The banks of a completely partitioned array are scalar statics.
               const std::string hint =
                   G.getValueType()->isArrayTy() && rejection.why.find("at an offset") != std::string::npos ?
                       "; when its indices are constants once the loops are unrolled, partitioning it completely "
                       "(#pragma HLS array_partition complete) makes each element a scalar" :
                       "";
               transform_remarks::emitForGlobal(
                   pass, G, &F, rejection.at ? rejection.at : stores.front(),
                   "static " + name + " is written in a loop and stays in memory: " + rejection.why + hint);
            }
            continue;
         }
         for(const auto SI : stores)
         {
            const auto L = LI.getLoopFor(SI->getParent());
            bool covered = false;
            for(auto outer = L; outer && !covered; outer = outer->getParentLoop())
            {
               covered = llvm::is_contained(nests, outer);
            }
            if(covered)
            {
               continue;
            }
            Rejection rejection;
            isPromotableLoop(*L, one_instance, rejection);
            transform_remarks::emitForLoop(pass, &F, *L,
                                           "static " + name +
                                               " stays in memory across the loop that writes it, at depth " +
                                               std::to_string(L->getLoopDepth()) + ": " + rejection.why);
         }
      }
   }

   /// Rewrites the loads and stores of the loop on the values, then stores the value live at each exit, only when
   /// the path to that exit stored the static: dirty, a flag carried like the value, false before the loop and true
   /// at the end of each block of the loop with a store. A path without a store keeps its exit without a store, so
   /// the loop never writes the static where the original program did not.
   /// A store of a promoted static on an exit of its loop, when the path to the exit stored it (written). The value
   /// may be a load of another static that its own promotion replaces later: the handles follow the replacement.
   struct WriteBack
   {
      BasicBlock* exit;
      WeakTrackingVH written;
      WeakTrackingVH value;
      WeakTrackingVH address;
      MaybeAlign alignment;
   };

   /// The write-backs of the statics promoted across one loop. The statics stored in the same blocks share their flag:
   /// one SSA updater per set of store blocks, so that their exit stores go in one conditional block.
   struct LoopWriteBacks
   {
      std::map<std::vector<BasicBlock*>, std::unique_ptr<SSAUpdater>> flags;
      std::vector<WriteBack> pending;

      SSAUpdater& flag(std::vector<BasicBlock*> store_blocks, BasicBlock* preheader, StringRef name)
      {
         std::sort(store_blocks.begin(), store_blocks.end());
         auto& updater = flags[store_blocks];
         if(!updater)
         {
            auto& Ctx = preheader->getContext();
            updater = std::make_unique<SSAUpdater>();
            updater->Initialize(Type::getInt1Ty(Ctx), (name + ".dirty").str());
            updater->AddAvailableValue(preheader, ConstantInt::getFalse(Ctx));
            for(const auto BB : store_blocks)
            {
               updater->AddAvailableValue(BB, ConstantInt::getTrue(Ctx));
            }
         }
         return *updater;
      }

      /// Emits the stores, one static after the other, as each static would split the exits in turn: a store that
      /// always runs goes at the start of the exit, after its phis; a conditional one in a block entered when its flag
      /// is true, split from the start of the exit, unless a static with the same flag already has its block there.
      /// The order of the blocks is the one the schedule was measured with. True when an exit was split.
      bool emit(LoopInfo& LI)
      {
         bool split = false;
         std::map<std::pair<BasicBlock*, Value*>, BasicBlock*> store_blocks;
         for(const auto& WB : pending)
         {
            const auto BB = WB.exit;
            Value* written = WB.written;
            if(const auto C = dyn_cast<ConstantInt>(written))
            {
               if(C->isOne())
               {
                  IRBuilder<> B(BB, BB->getFirstInsertionPt());
                  B.CreateAlignedStore(WB.value, WB.address, WB.alignment);
               }
               continue;
            }
            auto& store_block = store_blocks[{BB, written}];
            if(store_block)
            {
               IRBuilder<> B(store_block->getTerminator());
               B.CreateAlignedStore(WB.value, WB.address, WB.alignment);
               continue;
            }
            // BB: phis, then a branch on the flag to the store block or to the rest of BB.
            const auto tail = BB->splitBasicBlock(BB->getFirstInsertionPt(), BB->getName() + ".rest");
            store_block = BasicBlock::Create(BB->getContext(), BB->getName() + ".writeback", BB->getParent(), tail);
            BB->getTerminator()->eraseFromParent();
            BranchInst::Create(store_block, tail, written, BB);
            IRBuilder<> B(store_block);
            B.CreateAlignedStore(WB.value, WB.address, WB.alignment);
            B.CreateBr(tail);
            if(const auto outer = LI.getLoopFor(BB))
            {
               outer->addBasicBlockToLoop(store_block, LI);
               outer->addBasicBlockToLoop(tail, LI);
            }
            split = true;
         }
         pending.clear();
         flags.clear();
         return split;
      }
   };

   /// Rewrites the loads and stores of the loop on the values, then records the store of the value live at each exit,
   /// to be done only when the path to that exit stored the static: written, a flag carried like the value, false
   /// before the loop and true at the end of each block of the loop with a store. A path without a store keeps its
   /// exit without a store, so the loop never writes the static where the original program did not.
   class StaticPromoter : public LoadAndStorePromoter
   {
      Value& address;
      SSAUpdater& SSA;
      SSAUpdater& dirty;
      const SmallVectorImpl<BasicBlock*>& exits;
      MaybeAlign alignment;
      LoopWriteBacks& write_backs;

    public:
      StaticPromoter(ArrayRef<const Instruction*> Insts, SSAUpdater& S, SSAUpdater& D, Value& address, StringRef name,
                     const SmallVectorImpl<BasicBlock*>& exits, MaybeAlign alignment, LoopWriteBacks& WBs)
          : LoadAndStorePromoter(Insts, S, name),
            address(address),
            SSA(S),
            dirty(D),
            exits(exits),
            alignment(alignment),
            write_backs(WBs)
      {
      }

      void doExtraRewritesBeforeFinalDeletion() override
      {
         for(const auto BB : exits)
         {
            // The value first, then the flag: the order of their phis is the one the schedule was measured with.
            const auto live_out = SSA.GetValueInMiddleOfBlock(BB);
            const auto written = dirty.GetValueInMiddleOfBlock(BB);
            if(const auto C = dyn_cast<ConstantInt>(written); C && C->isZero())
            {
               continue;
            }
            write_backs.pending.push_back(WriteBack{BB, written, live_out, &address, alignment});
         }
      }
   };

   /// Promotes G across L, recording its exit stores in WBs. True when it did.
   bool promoteInLoop(Loop& L, GlobalVariable& G, const StaticAccesses& info, LoopWriteBacks& WBs)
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
      std::vector<BasicBlock*> store_blocks;
      for(const auto I : in_loop)
      {
         if(isa<StoreInst>(I) &&
            std::find(store_blocks.begin(), store_blocks.end(), I->getParent()) == store_blocks.end())
         {
            store_blocks.push_back(I->getParent());
         }
      }
      auto& dirty = WBs.flag(store_blocks, preheader, G.getName());
      StaticPromoter promoter(const_in_loop, SSA, dirty, *address, G.getName(), exits, alignment, WBs);
      // The load may run on a path that does not read the static: its value is used only where the loop read it.
      const auto initial = B.CreateAlignedLoad(info.type, address, alignment, G.getName() + ".promoted");
      SSA.AddAvailableValue(preheader, initial);
      promoter.run(in_loop);
      if(StaticStateReport)
      {
         errs() << "static-state-promotion: " << G.getName() << " in " << preheader->getParent()->getName() << ", loop "
                << L.getHeader()->getName() << ": " << in_loop.size() << " accesses, " << exits.size() << " exits\n";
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
   if(transform_remarks::enabled())
   {
      remarkMissedPromotions(F, AM.getResult<LoopAnalysis>(F), candidates,
                             runsAsOneInstance(F, partial_module, top_names));
   }
   if(candidates.empty())
   {
      return PreservedAnalyses::all();
   }
   auto& LI = AM.getResult<LoopAnalysis>(F);
   const auto one_instance = runsAsOneInstance(F, partial_module, top_names);
   bool changed = false;
   bool cfg_changed = false;
   // The outermost loops of each nest that qualify: a static is loaded before the whole nest and stored back after it,
   // so no store is left between the loops of the nest (it would keep the nest from being flattened), and a static
   // accessed only in an inner loop is still carried across all the iterations of the nest.
   const auto nests = promotableNests(LI, one_instance);
   for(const auto L : nests)
   {
      LoopWriteBacks WBs;
      std::vector<GlobalVariable*> promoted;
      for(auto& [G, info] : candidates)
      {
         if(info.type && promoteInLoop(*L, *G, info, WBs))
         {
            promoted.push_back(G);
         }
      }
      cfg_changed |= WBs.emit(LI);
      changed |= !promoted.empty();
      // The accesses of the loop are gone, the preheader loads and the exit stores are new.
      for(const auto G : promoted)
      {
         auto& info = candidates[G];
         if(!collectStatic(*G, F, info))
         {
            info.type = nullptr;
         }
      }
   }
   if(!changed)
   {
      return PreservedAnalyses::all();
   }
   if(cfg_changed)
   {
      return PreservedAnalyses::none();
   }
   PreservedAnalyses PA;
   PA.preserveSet<CFGAnalyses>();
   PA.preserve<LoopAnalysis>();
   return PA;
}
#endif
