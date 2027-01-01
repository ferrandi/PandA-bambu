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
#ifndef NDEBUG
#define NDEBUG
#endif
#include "PointerResolutionPass.hpp"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Pass.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/Utils/ValueMapper.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Instruction.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/Transforms/Utils/BasicBlockUtils.h"

#include "debug_print.hpp"

#define PASS_PREFIX "[PTR_RES] "

#if PANDA_LLVM_CLANG_MAJOR > 9
#define make_unique std::make_unique
#else
#define make_unique llvm::make_unique
#endif

#define CREATE_FATAL_REPORT(msg) (llvm::Twine(msg) + " (" + __func__ + ":" + llvm::Twine(__LINE__) + ")")
#define REPORT_FATAL_ERROR_WITH_REPORT(msg)         \
   do                                               \
   {                                                \
      report_fatal_error(CREATE_FATAL_REPORT(msg)); \
   } while(false)

#define REPORT_WITH_PRINT(v, msg)          \
   do                                      \
   {                                       \
      (v)->print(llvm::errs());            \
      llvm::errs() << "\n";                \
      REPORT_FATAL_ERROR_WITH_REPORT(msg); \
   } while(false)

using namespace llvm;

namespace
{
   void printModuleOnFile(Module& M, const std::string& outPath)
   {
      std::error_code EC;
      raw_fd_ostream OS(outPath, EC,
#if PANDA_LLVM_CLANG_MAJOR >= 10
                        sys::fs::OF_None
#else
                        sys::fs::F_None
#endif
      );
      M.print(OS, nullptr);
   }

   Value* handleGEPInChain(Value* ptr, GetElementPtrInst* GEP, IRBuilder<>& b)
   {
      SmallVector<Value*, 4> idxs(GEP->idx_begin(), GEP->idx_end());
      if(GEP->isInBounds())
         return b.CreateInBoundsGEP(GEP->getSourceElementType(), ptr, idxs);
      return b.CreateGEP(GEP->getSourceElementType(), ptr, idxs);
   }

   Value* handleBitCastInChain(Value* ptr, BitCastInst* BC, IRBuilder<>& b)
   {
      return b.CreateBitCast(ptr, BC->getDestTy());
   }

   template <typename MemInst>
   void copyMemoryProperties(const MemInst* From, MemInst* To)
   {
#if PANDA_LLVM_CLANG_MAJOR >= 10
      To->setAlignment(From->getAlign());
#else
      To->setAlignment(From->getAlignment());
#endif

      To->setVolatile(From->isVolatile());

      if(From->isAtomic())
      {
         To->setOrdering(From->getOrdering());
#if PANDA_LLVM_CLANG_MAJOR <= 4
         To->setSynchScope(From->getSynchScope());
#else
         To->setSyncScopeID(From->getSyncScopeID());
#endif
      }
   }

   Value* handleLoadInChain(Value* ptr, LoadInst* LD, IRBuilder<>& b)
   {
      auto* newLD = b.CreateLoad(LD->getType(), ptr);
      copyMemoryProperties(LD, newLD);
      return newLD;
   }

   Value* handleStoreInChain(Value* ptr, StoreInst* ST, IRBuilder<>& b)
   {
      auto* newST = b.CreateStore(ST->getValueOperand(), ptr);
      copyMemoryProperties(ST, newST);
      return newST;
   }

   /// Replays `insts` (GEPs/bitcasts, then the load/store) on `ptr` at b's insert point;
   /// returns the last value built: the new load, or the new store
   Value* replayChain(Value* ptr, ArrayRef<Instruction*> insts, IRBuilder<>& b)
   {
      for(Instruction* inst : insts)
      {
         if(auto* GEP = dyn_cast<GetElementPtrInst>(inst))
            ptr = handleGEPInChain(ptr, GEP, b);
         else if(auto* BC = dyn_cast<BitCastInst>(inst))
            ptr = handleBitCastInChain(ptr, BC, b);
         else if(auto* LD = dyn_cast<LoadInst>(inst))
            ptr = handleLoadInChain(ptr, LD, b);
         else if(auto* ST = dyn_cast<StoreInst>(inst))
            ptr = handleStoreInChain(ptr, ST, b);
         else
            llvm_unreachable("Inside the chain there could be only GetElementPtr/BitCast/LoadInst/StoreInst");
      }
      return ptr;
   }

   inline bool areInstsInSameBB(Instruction* I1, Instruction* I2)
   {
      return I1->getParent() == I2->getParent();
   }

   bool isPointerUsedAsPayloadInStore(SmallVector<Instruction*, 4>& chain)
   {
      // For a store, make sure the chain feeds the *address*, not the stored value
      // (e.g. reject `store %select_derived_ptr, ptr %other`).
      assert(chain.size() >= 2);
      auto* lastPtr = chain[chain.size() - 2];
      auto* ST = cast<StoreInst>(chain.back());
      return ST->getValueOperand() == lastPtr;
   }

   Instruction* findSingleMemOpThroughChain(Value* root, SmallVector<Instruction*, 4>& chain)
   {
      LLVM_DEBUG(dbgs() << "  Finding singleMemOp through single use chain:");
      Value* cur = root;
      while(true)
      {
         LLVM_DEBUG(cur->print(dbgs()); dbgs() << " ;");
         if(!cur->hasOneUse())
            return nullptr;

         auto* user = cast<Instruction>(*cur->user_begin());

         if(isa<LoadInst>(user) || isa<StoreInst>(user))
         {
            chain.push_back(user);
            return user;
         }

         if(isa<GetElementPtrInst>(user) || isa<BitCastInst>(user))
         {
            chain.push_back(user);
            cur = user;
            continue;
         }

         return nullptr; // phi, call, another select, etc. — chain breaks
      }
   }

   SmallVector<PHINode*, 4> collectPhis(BasicBlock* BB)
   {
      assert(BB);
      SmallVector<PHINode*, 4> phis;
      for(auto& I : *BB)
      {
         if(auto* phi = dyn_cast<PHINode>(&I))
         {
            phis.push_back(phi);
         }
         else
         {
            break;
         }
      }
      return phis;
   }

   bool allPhisAreOnPointers(const SmallVector<PHINode*, 4>& phis)
   {
      return llvm::all_of(phis, [](const PHINode* phi) {
         return phi->getType()->isPointerTy();
      });
   }

   /// One edge of SW (or of a conditional branch) into MergeBB, for one phi: `insts` replayed on `base` rebuild the load/store
   struct EdgeRebuild
   {
      ConstantInt* caseVal;               // nullptr = SW's default, or an edge of a conditional branch
      Value* base;                        // dominates SW's block, hence every rebuilt block
      SmallVector<Instruction*, 8> insts; // sibling GEPs/bitcasts, then chain[1..] up to the load/store
   };

   struct ChainRebuild
   {
      SmallVector<Instruction*, 4> chain; // phi ... load/store, erased afterwards
      SmallVector<EdgeRebuild, 4> edges;  // only edges entering MergeBB; the last becomes the default
   };

   void splitSwitchChain(SwitchInst* SW, ChainRebuild& cr)
   {
      LLVMContext& ctx = SW->getContext();
      Function* f = SW->getFunction();
      auto* memInst = cr.chain.back();
      assert(isa<LoadInst>(memInst) || isa<StoreInst>(memInst));

      // This is done so the split is where the load/store is located
      IRBuilder<> b(memInst);

      auto* bbBeforeMemInst = memInst->getParent();
      auto* bbFromMemInstOn = memInst->getParent()->splitBasicBlock(memInst);

      bbBeforeMemInst->getTerminator()->eraseFromParent();
      b.SetInsertPoint(bbBeforeMemInst);
      // the default is a placeholder until the default edge is wired below
      auto* newSW = b.CreateSwitch(SW->getCondition(), bbFromMemInstOn, cr.edges.size() - 1);

      PHINode* mergeLoadPhi = nullptr;
      if(isa<LoadInst>(memInst))
      {
         auto* LD = cast<LoadInst>(memInst);
         b.SetInsertPoint(bbFromMemInstOn, bbFromMemInstOn->getFirstInsertionPt());
         mergeLoadPhi = b.CreatePHI(LD->getType(), cr.edges.size());
         LD->replaceAllUsesWith(mergeLoadPhi);
      }

      // One edge of SW into MergeBB: a new block rebuilding the load/store on that edge's address
      const auto emitEdge = [&](const EdgeRebuild& e) {
         auto* newBB = BasicBlock::Create(ctx, "", f, bbFromMemInstOn);
         b.SetInsertPoint(newBB);
         Value* memOp = replayChain(e.base, e.insts, b);
         if(mergeLoadPhi)
            mergeLoadPhi->addIncoming(memOp, newBB);
         b.CreateBr(bbFromMemInstOn);
         return newBB;
      };
      newSW->setDefaultDest(emitEdge(cr.edges.back()));
      for(const EdgeRebuild& e : ArrayRef<EdgeRebuild>(cr.edges).drop_back())
         newSW->addCase(e.caseVal, emitEdge(e));
   }

   void eraseInstWithRevIters(SmallVector<Instruction*, 4>::reverse_iterator begin, SmallVector<Instruction*, 4>::reverse_iterator end)
   {
      for(auto it = begin; it != end; ++it)
      {
         (*it)->eraseFromParent();
      }
   }

   struct SwitchChainToMemOp
   {
      SwitchInst* SW;
      BasicBlock* MergeBB;
      SmallVector<ChainRebuild, 4> chains; // one per phi of MergeBB
   };

   /// A switch case that only computes the address one of MergeBB's phis takes from it:
   /// GEPs/bitcasts with a single use each, inside BB except for the last one, whose use
   /// is a phi in MergeBB, then `br MergeBB`. An empty `br MergeBB` is the chain of length 0.
   /// InstCombine leaves this shape when it merges the per-bank loads of a switch into a load
   /// through a phi of GEPs and, with more than two banks, cannot sink the GEPs.
   bool isSiblingBlock(BasicBlock* BB, BasicBlock* MergeBB)
   {
      auto* br = dyn_cast<BranchInst>(BB->getTerminator());
      if(!br || !br->isUnconditional() || br->getSuccessor(0) != MergeBB || !BB->getUniquePredecessor())
         return false;
      for(Instruction& I : *BB)
      {
         if(&I == br)
            break;
         if((!isa<GetElementPtrInst>(I) && !isa<BitCastInst>(I)) || !I.hasOneUse())
            return false;
         auto* user = cast<Instruction>(*I.user_begin());
         const bool last = I.getNextNode() == br;
         if(last ? !(isa<PHINode>(user) && user->getParent() == MergeBB) : user->getParent() != BB)
            return false;
      }
      return true;
   }

   /// The terminator every edge into MergeBB comes from, directly or through a sibling block
   /// (isSiblingBlock); nullptr if there is none.
   Instruction* getDiamondTerminator(BasicBlock* MergeBB)
   {
      Instruction* term = nullptr;
      for (BasicBlock* pred : predecessors(MergeBB))
      {
         BasicBlock* origin = pred;
         if (isSiblingBlock(pred, MergeBB))
            origin = pred->getUniquePredecessor();
         Instruction* curTerm = origin->getTerminator();
         if (term && curTerm != term)
            return nullptr;
         term = curTerm;
      }

      return term && term->getParent() != MergeBB ? term : nullptr;
   }

   /// The switch every edge into MergeBB comes from; nullptr if there is none.
   SwitchInst* getDiamondSwitch(BasicBlock* MergeBB)
   {
      return dyn_cast_or_null<SwitchInst>(getDiamondTerminator(MergeBB));
   }

   /// The conditional branch both edges into MergeBB come from; nullptr if there is none. With
   /// one edge only, MergeBB may be the exit of a loop that the branch closes: not a diamond.
   BranchInst* getDiamondBranch(BasicBlock* MergeBB)
   {
      auto* BR = dyn_cast_or_null<BranchInst>(getDiamondTerminator(MergeBB));
      return BR && BR->isConditional() && std::distance(pred_begin(MergeBB), pred_end(MergeBB)) == 2 ? BR : nullptr;
   }

   /// Walks `v` back through the pointer operands of the GEPs/bitcasts it is built with in
   /// `sibling` (isSiblingBlock: one linear chain per phi), appending them in program order;
   /// returns the value they start from, defined outside the sibling
   Value* collectSiblingChain(Value* v, BasicBlock* sibling, SmallVector<Instruction*, 8>& insts)
   {
      const auto start = insts.size();
      for(auto* I = dyn_cast<Instruction>(v); sibling && I && I->getParent() == sibling; I = dyn_cast<Instruction>(v))
      {
         insts.push_back(I);
         v = I->getOperand(0); // pointer operand of both GEP and bitcast
      }
      std::reverse(insts.begin() + start, insts.end());
      return v;
   }

   /// Appends to `edges` what rebuilds `chain`'s load/store on the address that the edge of `term`
   /// to `succ` brings to MergeBB; nothing when that edge bypasses MergeBB, as its value never
   /// reaches it.
   /// The base is used in the sibling but defined outside it, so it dominates term's block, which
   /// dominates MergeBB: the rebuilt blocks need no clone of the sibling
   void collectEdge(Instruction* term, BasicBlock* succ, ConstantInt* caseVal, BasicBlock* MergeBB,
                    ArrayRef<Instruction*> chain, SmallVector<EdgeRebuild, 4>& edges)
   {
      auto* phi = cast<PHINode>(chain[0]);
      auto* from = succ == MergeBB ? term->getParent() : succ;
      if(phi->getBasicBlockIndex(from) < 0)
         return;
      EdgeRebuild e{caseVal, nullptr, {}};
      e.base = collectSiblingChain(phi->getIncomingValueForBlock(from), succ == MergeBB ? nullptr : from, e.insts);
      e.insts.append(chain.begin() + 1, chain.end());
      edges.push_back(std::move(e));
   }

   /// The edges of SW entering MergeBB (collectEdge): the last one (SW's default when it enters)
   /// becomes the new default.
   SmallVector<EdgeRebuild, 4> collectEdges(SwitchInst* SW, BasicBlock* MergeBB, ArrayRef<Instruction*> chain)
   {
      SmallVector<EdgeRebuild, 4> edges;
      for(auto& caseIt : SW->cases())
         collectEdge(SW, caseIt.getCaseSuccessor(), caseIt.getCaseValue(), MergeBB, chain, edges);
      collectEdge(SW, SW->getDefaultDest(), nullptr, MergeBB, chain, edges);
      return edges;
   }

   /// Collects in `chain` phi, the single-use instructions its address goes through and the
   /// load/store they end in; false if they do not end in one in phi's block.
   bool collectPhiChain(PHINode* phi, SmallVector<Instruction*, 4>& chain)
   {
      chain.push_back(phi);
      auto* memInst = findSingleMemOpThroughChain(phi, chain);
      return memInst && !(isa<StoreInst>(memInst) && isPointerUsedAsPayloadInStore(chain)) &&
             areInstsInSameBB(phi, memInst);
   }

   /// After the chains are split and erased, MergeBB has no phis left, so `term`, the switch or
   /// the conditional branch of the diamond, only picks between paths that all reach MergeBB: it
   /// becomes `br MergeBB` and MergeBB is merged into its block. Skipped when an edge of `term`
   /// bypasses MergeBB.
   void foldIntoMergeBB(Instruction* term, BasicBlock* MergeBB)
   {
      // getDiamondTerminator guarantees every successor other than MergeBB is a sibling block
      // (isSiblingBlock) with term's block as its only predecessor: its address chain lost its
      // only use with the erased phi, so the block is dead; the set dedups repeated cases
      SmallSetVector<BasicBlock*, 4> forwarders;
      for(BasicBlock* succ : successors(term->getParent()))
      {
         if(succ == MergeBB)
            continue;
         if(succ->getSingleSuccessor() != MergeBB)
            return; // ponytail: an edge bypasses MergeBB, the forwarders stay
         forwarders.insert(succ);
      }

      BranchInst::Create(MergeBB, term);
      term->eraseFromParent();
      for(BasicBlock* fwd : forwarders)
         fwd->eraseFromParent();
      const bool merged = MergeBlockIntoPredecessor(MergeBB);
      assert(merged && "MergeBB must have term's block as its single predecessor");
      (void)merged;
   }

   /// This pass is done to recognize this pattern and move the load/store
   /// towards their specific memory:
   ///               bb0
   ///             /  |  \
   ///            |  bb2  bb3
   ///             \  |  /
   ///            bb_merge
   /// In bb0 there is a switch, in bb2 and bb3 there is only a br to bb_merge
   /// and in bb_merge there is a phi on the memories that are used in a load/store.
   /// The pass splits the bb_merge in proximity of load/store and creates as many bbs
   /// as there were in the switch with the specific memory used. The bb2, bb3 are destroyed
   /// and also the phi on the GEPs, then the bb0 and bb_merge are reassembled
   /// The pass does not use the Alias Analysis because I suppose that all the GEPs
   /// are on different memories. To be fair AA should be used
   /// The diamond is matched from the merge block: every predecessor of MergeBB must come
   /// from one switch, while the switch's other edges may bypass MergeBB (e.g. a default
   /// that goes elsewhere).
   bool runOnSwitchPointers(Module& M)
   {
      LLVM_DEBUG(dbgs() << PASS_PREFIX "Running switch on pointers\n");
      bool changed = false;
      SmallVector<SwitchChainToMemOp, 4> switchChains;
      for (auto& F : M)
      {
         if (F.isDeclaration())
            continue;

         // From the last block to the first: the address of a diamond can be a pointer loaded through
         // an earlier one, whose split replaces that load. The later diamond is split before that
         for (BasicBlock* MergeBB : post_order(&F))
         {
            SmallVector<PHINode*, 4> MergePhis = collectPhis(MergeBB);
            // there should be at least one phi and all phis should be on pointers
            if (MergePhis.empty() || !allPhisAreOnPointers(MergePhis))
               continue;

            LLVM_DEBUG(dbgs() << "  Checking if there is a diamond config with a switch\n");
            auto* SW = getDiamondSwitch(MergeBB);
            if (!SW)
               continue;

            LLVM_DEBUG(dbgs() << "  Collecting the chains\n");
            bool woErrs = true;
            SmallVector<ChainRebuild, 4> chainsToProcess;
            for (PHINode* phi : MergePhis)
            {
               SmallVector<Instruction*, 4> chain;
               if(!collectPhiChain(phi, chain))
               {
                  woErrs = false;
                  break;
               }
               auto edges = collectEdges(SW, MergeBB, chain);
               chainsToProcess.push_back({std::move(chain), std::move(edges)});
            }

            if(woErrs)
            {
               switchChains.push_back({SW, MergeBB, std::move(chainsToProcess)});
            }
         }
      }

      for(auto& switchChain : switchChains)
      {
         for(ChainRebuild& cr : switchChain.chains)
         {
            changed = true;
            splitSwitchChain(switchChain.SW, cr);
         }
      }

      for(auto& switchChain : switchChains)
      {
         for(ChainRebuild& cr : switchChain.chains)
            eraseInstWithRevIters(cr.chain.rbegin(), cr.chain.rend());
         foldIntoMergeBB(switchChain.SW, switchChain.MergeBB);
      }

      return changed;
   }

   inline bool isSelectOnPointers(SelectInst* select)
   {
      return select->getType()->isPointerTy();
   }

   /// Two pointers points to the same memory if the result of the
   /// Alias Analysis on the pointers is MustAlias or PartialAlias
   bool arePointersToSameMemory(AAResults& AA, Value* ptr1, Value* ptr2)
   {
      assert(ptr1 && ptr2 && "One of the two pointers is nullptr");
#if PANDA_LLVM_CLANG_MAJOR < 12
      MemoryLocation loc1(ptr1);
      MemoryLocation loc2(ptr2);
      AliasResult aliasResult = AA.alias(loc1, loc2);
#else
      AliasResult aliasResult = AA.alias(ptr1, ptr2);
#endif
      return aliasResult == AliasResult::MustAlias || aliasResult == AliasResult::PartialAlias;
   }

   /// Splits memInst's block at memInst and replaces memInst with one load/store for each value of
   /// `cond`, rebuilt on that edge's address. Its old address chain is left for the caller to erase
   void splitMemOpInTwo(Value* cond, Instruction* memInst, const EdgeRebuild& onTrue, const EdgeRebuild& onFalse)
   {
      assert(isa<LoadInst>(memInst) || isa<StoreInst>(memInst));
      LLVMContext& ctx = memInst->getContext();
      Function* f = memInst->getFunction();
      // This is done so the split is where the load/store is located
      IRBuilder<> b(memInst);

      auto* bbBeforeMemInst = memInst->getParent();
      auto* bbFromMemInstOn = memInst->getParent()->splitBasicBlock(memInst);
      auto* trueBB = BasicBlock::Create(ctx, "", f, bbFromMemInstOn);
      auto* falseBB = BasicBlock::Create(ctx, "", f, bbFromMemInstOn);

      bbBeforeMemInst->getTerminator()->eraseFromParent();
      b.SetInsertPoint(bbBeforeMemInst);
      b.CreateCondBr(cond, trueBB, falseBB);

      PHINode* phi = nullptr;
      if(isa<LoadInst>(memInst))
      {
         auto* LD = cast<LoadInst>(memInst);
         b.SetInsertPoint(bbFromMemInstOn, bbFromMemInstOn->getFirstInsertionPt());
         phi = b.CreatePHI(LD->getType(), 2);
         LD->replaceAllUsesWith(phi);
      }

      const auto emitSide = [&](BasicBlock* BB, const EdgeRebuild& e) {
         b.SetInsertPoint(BB);
         Value* memOp = replayChain(e.base, e.insts, b);
         if(phi)
            phi->addIncoming(memOp, BB);
         b.CreateBr(bbFromMemInstOn);
      };
      emitSide(trueBB, onTrue);
      emitSide(falseBB, onFalse);
   }

   void splitSelectChain(SmallVector<Instruction*, 4>& chain)
   {
      auto* select = cast<SelectInst>(chain[0]);
      const SmallVector<Instruction*, 8> insts(chain.begin() + 1, chain.end());
      splitMemOpInTwo(select->getCondition(), chain.back(), {nullptr, select->getTrueValue(), insts},
                      {nullptr, select->getFalseValue(), insts});
   }

   /// This pass is done to split this type of operation:
   /// %ptr = select %2, %ptr1, %ptr2
   /// load/store on %ptr
   /// but if %ptr1 and %ptr2 are pointers to different memories, the select
   /// should be split and also the load/store and it becomes
   /// br %2, bb1, bb2
   /// bb1:
   /// load/store on %ptr1
   /// br merge
   /// bb2:
   /// load/store on %ptr2
   /// br merge
   /// merge:
   /// (optional phi if there is a load)
   /// The pass manages also when there is a bitcast or and GEPs between the
   /// select and the load/store
   bool runOnSelectPointers(Module& M, llvm::function_ref<llvm::AAResults&(llvm::Function&)> GetAA)
   {
      bool changed = false;
      SmallVector<SmallVector<Instruction*, 4>, 4> chainsToProcess;
      for(auto& F : M)
      {
         if(F.isDeclaration())
            continue;

         auto& AA = GetAA(F);
         for(auto& BB : F)
         {
            for(auto& I : BB)
            {
               if(auto* select = dyn_cast<SelectInst>(&I))
               {
                  Value* trueVal = select->getTrueValue();
                  Value* falseVal = select->getFalseValue();
                  if(!isSelectOnPointers(select) || arePointersToSameMemory(AA, trueVal, falseVal))
                     continue;

                  SmallVector<Instruction*, 4> chain;
                  chain.push_back(select);
                  auto* finalMemInst = findSingleMemOpThroughChain(select, chain);

                  if(!finalMemInst)
                     continue;

                  if(isa<StoreInst>(finalMemInst) && isPointerUsedAsPayloadInStore(chain))
                     continue;

                  if(!areInstsInSameBB(select, finalMemInst))
                     continue;

                  chainsToProcess.emplace_back(chain);
               }
            }
         }
      }

      for(SmallVector<Instruction*, 4>& chain : chainsToProcess)
      {
         changed = true;
         splitSelectChain(chain);
      }

      for(SmallVector<Instruction*, 4>& chain : chainsToProcess)
      {
         eraseInstWithRevIters(chain.rbegin(), chain.rend());
      }

      return changed;
   }

   /// The object a pointer is computed from, through GEPs and bitcasts.
   const Value* getRootPointer(const Value* v)
   {
      while(isa<GEPOperator>(v) || isa<BitCastOperator>(v))
         v = cast<Operator>(v)->getOperand(0);
      return v;
   }

   /// True if one load/store cannot serve both addresses: they are in different objects, and at
   /// least one may be a parameter, whose interface needs its own accesses. Bambu can share an
   /// access between local arrays, and splitting it costs a cycle.
   bool needsOneAccessEach(const Value* ptr1, const Value* ptr2)
   {
      const auto isOwnMemory = [](const Value* v) { return isa<AllocaInst>(v) || isa<GlobalVariable>(v); };
      const Value* root1 = getRootPointer(ptr1);
      const Value* root2 = getRootPointer(ptr2);
      return root1 != root2 && !(isOwnMemory(root1) && isOwnMemory(root2));
   }

   struct BranchChainToMemOp
   {
      BranchInst* BR;
      BasicBlock* MergeBB;
      SmallVector<ChainRebuild, 4> chains; // one per phi of MergeBB, edges: true, false
   };

   /// The same as runOnSwitchPointers for a conditional branch:
   ///       br i1 %c, label %A, label %B
   ///    A: br label %M
   ///    B: br label %M
   ///    M: %p = phi ptr [ %a, %A ], [ %b, %B ]
   ///       %v = load float, ptr %p
   /// becomes
   ///       br i1 %c, label %A, label %B
   ///    A: %va = load float, ptr %a
   ///       br label %M
   ///    B: %vb = load float, ptr %b
   ///       br label %M
   ///    M: %v = phi float [ %va, %A ], [ %vb, %B ]
   /// CSROA leaves it with two banks: InstCombine merges the per-bank loads back into one and
   /// narrows the switch on the bank to one bit, then to a branch.
   /// Skipped when no phi of MergeBB needs it (needsOneAccessEach).
   bool runOnBranchPointers(Module& M)
   {
      LLVM_DEBUG(dbgs() << PASS_PREFIX "Running pass for branch case\n");
      SmallVector<BranchChainToMemOp, 4> branchChains;
      for(auto& F : M)
      {
         if(F.isDeclaration())
            continue;

         // From the last block to the first, as in runOnSwitchPointers
         for(BasicBlock* MergeBB : post_order(&F))
         {
            SmallVector<PHINode*, 4> phis = collectPhis(MergeBB);
            if(phis.empty() || !allPhisAreOnPointers(phis))
               continue;
            auto* BR = getDiamondBranch(MergeBB);
            if(!BR)
               continue;

            bool valid = true;
            bool needed = false;
            SmallVector<ChainRebuild, 4> chains;
            for(PHINode* phi : phis)
            {
               SmallVector<Instruction*, 4> chain;
               valid = collectPhiChain(phi, chain);
               if(!valid)
                  break;
               SmallVector<EdgeRebuild, 4> edges;
               for(unsigned i : {0u, 1u})
                  collectEdge(BR, BR->getSuccessor(i), nullptr, MergeBB, chain, edges);
               assert(edges.size() == 2 && "getDiamondBranch: both edges of BR enter MergeBB");
               needed |= needsOneAccessEach(edges[0].base, edges[1].base);
               chains.push_back({std::move(chain), std::move(edges)});
            }
            if(valid && needed)
               branchChains.push_back({BR, MergeBB, std::move(chains)});
         }
      }

      for(auto& bc : branchChains)
         for(ChainRebuild& cr : bc.chains)
            splitMemOpInTwo(bc.BR->getCondition(), cr.chain.back(), cr.edges[0], cr.edges[1]);

      for(auto& bc : branchChains)
      {
         for(ChainRebuild& cr : bc.chains)
            eraseInstWithRevIters(cr.chain.rbegin(), cr.chain.rend());
         foldIntoMergeBB(bc.BR, bc.MergeBB);
      }

      return !branchChains.empty();
   }
} // namespace

namespace llvm
{
   bool PointerResolutionPass::exec(Module& M, llvm::function_ref<llvm::AAResults&(llvm::Function&)> GetAA)
   {
      LLVM_DEBUG(dbgs() << "Started Pass: POINTER RESOLUTION\n");
      LLVM_DEBUG(printModuleOnFile(M, outdirNameCmd + "/before_pointer_resolution.ll"));
      bool changed = false;

      changed |= runOnSelectPointers(M, GetAA);
      LLVM_DEBUG(dbgs() << "[PTR_RES] Ending run on select\n");
      changed |= runOnBranchPointers(M);
      LLVM_DEBUG(dbgs() << "[PTR_RES] Ending run on branch\n");
      changed |= runOnSwitchPointers(M);

      LLVM_DEBUG(printModuleOnFile(M, outdirNameCmd + "/after_pointer_resolution.ll"));
      assert(!llvm::verifyModule(M, &llvm::errs()));
      LLVM_DEBUG(dbgs() << "Ended Pass: POINTER RESOLUTION\n");
      return changed;
   }

   bool PointerResolutionPass::runOnModule(Module& M)
   {
#if PANDA_LLVM_CLANG_MAJOR < 13
      auto GetAA = [&](llvm::Function& F) -> llvm::AAResults& {
         return getAnalysis<llvm::AAResultsWrapperPass>(F).getAAResults();
      };
      return exec(M, GetAA);
#else
      REPORT_FATAL_ERROR_WITH_REPORT("Call to runOnModule not expected with current LLVM version");
      return false;
#endif
   }

   StringRef PointerResolutionPass::getPassName() const
   {
      return "POINTER-RESOLUTION";
   }

   void PointerResolutionPass::getAnalysisUsage(AnalysisUsage& AU) const
   {
      AU.addRequired<llvm::AAResultsWrapperPass>();
      AU.setPreservesAll();
   }

#if PANDA_LLVM_CLANG_MAJOR >= 13
   PreservedAnalyses PointerResolutionPass::run(Module& M, ModuleAnalysisManager& MAM)
   {
      MAM.invalidate(M, llvm::PreservedAnalyses::none());
      auto& FAM = MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
      auto GetAA = [&](llvm::Function& F) -> llvm::AAResults& { return FAM.getResult<llvm::AAManager>(F); };

      const auto changed = exec(M, GetAA);
      return (changed ? llvm::PreservedAnalyses::none() : llvm::PreservedAnalyses::all());
   }
#endif

   char PointerResolutionPass::ID = 0;
} // namespace llvm
