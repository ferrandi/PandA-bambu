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
 * @file CopyLoopForwardingPass.cpp
 * @brief Removal of the element-wise copy loops of aggregates, the loop counterpart of MemCpyOpt.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#include "CopyLoopForwardingPass.hpp"

#if LLVM_VERSION_MAJOR >= 13
#include "plugin_includes.hpp"

#include "TransformRemarks.hpp"

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/AliasAnalysis.h"
#include "llvm/Analysis/AssumptionCache.h"
#include "llvm/Analysis/BasicAliasAnalysis.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Analysis/MemoryLocation.h"
#include "llvm/Analysis/PostDominators.h"
#include "llvm/Analysis/ScalarEvolution.h"
#include "llvm/Analysis/ScalarEvolutionExpressions.h"
#include "llvm/Analysis/ScopedNoAliasAA.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/Analysis/TypeBasedAliasAnalysis.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Metadata.h"
#include "llvm/Support/Alignment.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"

#include <algorithm>
#include <map>
#include <pugixml.hpp>
#include <set>
#include <string>
#include <vector>

using namespace llvm;

static cl::opt<bool> CopyLoopReport("panda-copy-loop-report", cl::init(false),
                                    cl::desc("Report the copy loops removed or unrolled by CopyLoopForwardingPass"));

namespace
{
   /// Upper bounds of the enumeration that checks the region a copy loop writes: a larger copy is left alone.
   constexpr uint64_t maxEnumeratedIterations = 1u << 16;
   constexpr uint64_t maxRegionBytes = 1u << 20;
   /// A forwarding or a stack move can enable another one (a chain of copies): the function is scanned again, up to
   /// this many times. Each scan rewrites every copy it can, so this bounds the length of a chain, not the copies.
   constexpr unsigned maxRounds = 16;

   /// Affine address: base + offset + sum(step * iteration) over the loops of the nest.
   struct AffineAddress
   {
      int64_t offset = 0;
      std::map<const Loop*, int64_t> steps;
   };

   /// One copied element: the store of a value loaded in the same iteration.
   struct CopyElement
   {
      StoreInst* store;
      LoadInst* load;
      AffineAddress dst;
      AffineAddress src;
      uint64_t bytes;
   };

   /// A recognized copy loop nest: the bytes [dstOffset, dstOffset + bytes) after dstBase receive the bytes
   /// [srcOffset, srcOffset + bytes) after srcBase.
   struct CopyLoop
   {
      Loop* L = nullptr;
      std::vector<CopyElement> elements;
      Value* dstBase = nullptr;
      Value* srcBase = nullptr;
      int64_t dstOffset = 0;
      int64_t srcOffset = 0;
      uint64_t bytes = 0;
      uint64_t copiedElements = 0;
   };

   /// How a local object is used outside a copy loop.
   struct ObjectUses
   {
      SmallVector<Instruction*, 8> reads;
      SmallVector<Instruction*, 8> writes;
   };

   enum class CallAccess
   {
      unsupported,
      read,
      write
   };

   /// Records the first reason a check fails, for the remarks, and returns false.
   bool reject(std::string* why, const Twine& reason)
   {
      if(why && why->empty())
      {
         *why = reason.str();
      }
      return false;
   }

   bool hasLoopMetadata(const Loop* L, StringRef prefix)
   {
      const auto* loopID = L->getLoopID();
      if(!loopID)
      {
         return false;
      }
      for(unsigned i = 1, e = loopID->getNumOperands(); i < e; ++i)
      {
         const auto* md = dyn_cast<MDNode>(loopID->getOperand(i));
         if(!md || md->getNumOperands() == 0)
         {
            continue;
         }
         const auto* name = dyn_cast<MDString>(md->getOperand(0));
         if(name && name->getString().substr(0, prefix.size()) == prefix)
         {
            return true;
         }
      }
      return false;
   }

   /// Adds the option `name` to the loop ID of L, dropping first the options that start with `dropPrefix` (if any).
   void addLoopMetadata(Loop* L, StringRef name, StringRef dropPrefix = StringRef())
   {
      auto& ctx = L->getHeader()->getContext();
      SmallVector<Metadata*, 4> ops;
      // Placeholder for the self reference.
      ops.push_back(nullptr);
      if(const auto* loopID = L->getLoopID())
      {
         for(unsigned i = 1, e = loopID->getNumOperands(); i < e; ++i)
         {
            const auto* md = dyn_cast<MDNode>(loopID->getOperand(i));
            const auto* option = md && md->getNumOperands() ? dyn_cast<MDString>(md->getOperand(0)) : nullptr;
            if(!dropPrefix.empty() && option && option->getString().substr(0, dropPrefix.size()) == dropPrefix)
            {
               continue;
            }
            ops.push_back(loopID->getOperand(i));
         }
      }
      ops.push_back(MDNode::get(ctx, MDString::get(ctx, name)));
      auto* newLoopID = MDNode::getDistinct(ctx, ops);
      newLoopID->replaceOperandWith(0, newLoopID);
      L->setLoopID(newLoopID);
   }

   /// Decomposes a pointer SCEV into base + offset + sum(step * iteration) over the loops of the nest of outer.
   bool decompose(ScalarEvolution& SE, const SCEV* ptr, const Loop* outer, Value*& base, AffineAddress& addr)
   {
      const SCEV* s = ptr;
      while(const auto* AR = dyn_cast<SCEVAddRecExpr>(s))
      {
         const auto* step = dyn_cast<SCEVConstant>(AR->getStepRecurrence(SE));
         if(!AR->isAffine() || !step || !outer->contains(AR->getLoop()) || addr.steps.count(AR->getLoop()))
         {
            return false;
         }
         addr.steps[AR->getLoop()] = step->getAPInt().getSExtValue();
         s = AR->getStart();
      }
      const auto* baseSCEV = dyn_cast<SCEVUnknown>(SE.getPointerBase(s));
      if(!baseSCEV)
      {
         return false;
      }
      const auto* offset = dyn_cast<SCEVConstant>(SE.getMinusSCEV(s, baseSCEV));
      if(!offset)
      {
         return false;
      }
      base = baseSCEV->getValue();
      addr.offset = offset->getAPInt().getSExtValue();
      return true;
   }

   bool isLifetimeMarker(const Instruction* I)
   {
      const auto* II = dyn_cast<IntrinsicInst>(I);
      return II &&
             (II->getIntrinsicID() == Intrinsic::lifetime_start || II->getIntrinsicID() == Intrinsic::lifetime_end);
   }

   /// The innermost loop of the nest of L that contains BB.
   const Loop* innermostLoop(const Loop* L, const BasicBlock* BB)
   {
      const Loop* innermost = L;
      for(const auto* sub : L->getLoopsInPreorder())
      {
         if(sub->contains(BB) && sub->getLoopDepth() > innermost->getLoopDepth())
         {
            innermost = sub;
         }
      }
      return innermost;
   }

   /// Recognizes the copy loop nest rooted at L: constant trip counts, no memory operation other than stores of
   /// values loaded in the same iteration (same type, no conversion), at affine addresses relative to one destination
   /// base and one source base, the stores covering a contiguous region exactly once.
   bool recognizeCopyLoop(Loop* L, ScalarEvolution& SE, DominatorTree& DT, const DataLayout& DL, CopyLoop& copy,
                          std::string* why = nullptr)
   {
      if(!L->getLoopPreheader() || !L->getExitBlock() || !L->getLoopLatch())
      {
         return reject(why, "the loop has more than one entry, exit or latch block");
      }
      std::map<const Loop*, uint64_t> tripCounts;
      for(auto* sub : L->getLoopsInPreorder())
      {
         // The trip count counts the executions of the header: a block that dominates the latch runs that many times
         // only when the loop leaves from its latch (a loop that leaves from its header runs its body once less).
         const auto trip = SE.getSmallConstantTripCount(sub);
         if(!trip || !sub->getLoopLatch() || sub->getExitingBlock() != sub->getLoopLatch())
         {
            return reject(why, trip ? "a loop of the nest does not leave from its latch" :
                                      "a loop of the nest has no trip count known at compile time");
         }
         // A nested loop runs its whole trip count in every iteration of its parent.
         if(sub != L && !DT.dominates(sub->getHeader(), sub->getParentLoop()->getLoopLatch()))
         {
            return reject(why, "an inner loop does not run in every iteration of its parent");
         }
         tripCounts[sub] = trip;
      }
      SmallPtrSet<const Instruction*, 16> copyLoads;
      for(auto* BB : L->blocks())
      {
         for(auto& I : *BB)
         {
            // The nest must be dead once the copy is gone: nothing it computes is used outside of it.
            for(const auto* U : I.users())
            {
               if(!L->contains(cast<Instruction>(U)))
               {
                  return reject(why, "a value computed in the loop is used after it");
               }
            }
            if(auto* SI = dyn_cast<StoreInst>(&I))
            {
               auto* LI = dyn_cast<LoadInst>(SI->getValueOperand());
               if(!SI->isSimple() || !LI || !LI->isSimple() || !LI->hasOneUse() || LI->getParent() != BB)
               {
                  return reject(why, "a store does not write a value just loaded, unchanged");
               }
               // Every element is copied once per iteration of its loop.
               const auto* inner = innermostLoop(L, BB);
               if(!DT.dominates(BB, inner->getLoopLatch()))
               {
                  return reject(why, "an element is copied only in some iterations");
               }
               CopyElement element{SI, LI, {}, {}, DL.getTypeStoreSize(LI->getType()).getFixedValue()};
               Value* dstBase = nullptr;
               Value* srcBase = nullptr;
               if(!decompose(SE, SE.getSCEV(SI->getPointerOperand()), L, dstBase, element.dst) ||
                  !decompose(SE, SE.getSCEV(LI->getPointerOperand()), L, srcBase, element.src) ||
                  element.dst.steps != element.src.steps)
               {
                  return reject(why, "an address is not an affine function of the loop counters, or the source and "
                                     "the destination advance at different steps");
               }
               for(const auto& loopStep : element.dst.steps)
               {
                  if(!loopStep.first->contains(BB))
                  {
                     return reject(why, "an address depends on the counter of a loop that does not contain it");
                  }
               }
               if(copy.elements.empty())
               {
                  copy.dstBase = dstBase;
                  copy.srcBase = srcBase;
               }
               else if(copy.dstBase != dstBase || copy.srcBase != srcBase ||
                       element.src.offset - element.dst.offset !=
                           copy.elements.front().src.offset - copy.elements.front().dst.offset)
               {
                  return reject(why, "the stores do not copy one object into another at a fixed distance");
               }
               copyLoads.insert(LI);
               copy.elements.push_back(element);
               continue;
            }
            // An invoke is a terminator and a call: it is not part of a copy.
            if(isa<LoadInst>(&I) || isa<PHINode>(&I) || (I.isTerminator() && !isa<CallBase>(&I)) ||
               isa<DbgInfoIntrinsic>(&I))
            {
               continue;
            }
            if(I.mayHaveSideEffects() || I.mayReadFromMemory() || isa<CallBase>(&I))
            {
               return reject(why, "the loop does something else than copying (a call or another side effect)");
            }
         }
      }
      if(copy.elements.empty() || copy.dstBase == copy.srcBase)
      {
         return reject(why, copy.elements.empty() ? "the loop has no store" : "the loop copies an object onto itself");
      }
      for(auto* BB : L->blocks())
      {
         for(auto& I : *BB)
         {
            if(isa<LoadInst>(&I) && !copyLoads.count(&I))
            {
               return reject(why, "the loop reads memory for something else than the copy");
            }
         }
      }
      // The bases must be available before the nest.
      for(auto* base : {copy.dstBase, copy.srcBase})
      {
         if(auto* I = dyn_cast<Instruction>(base))
         {
            if(L->contains(I) || !DT.dominates(I, L->getLoopPreheader()->getTerminator()))
            {
               return reject(why, "the source or the destination is computed in the loop");
            }
         }
      }
      // The written bytes must form a contiguous region, each byte written once.
      int64_t lo = INT64_MAX;
      int64_t hi = INT64_MIN;
      std::vector<std::pair<int64_t, uint64_t>> writes;
      for(const auto& element : copy.elements)
      {
         std::vector<std::pair<const Loop*, int64_t>> loops;
         uint64_t combinations = 1;
         for(const auto& [loop, trip] : tripCounts)
         {
            if(!loop->contains(element.store))
            {
               continue;
            }
            const auto stepIt = element.dst.steps.find(loop);
            loops.emplace_back(loop, stepIt == element.dst.steps.end() ? 0 : stepIt->second);
            combinations *= trip;
            if(combinations > maxEnumeratedIterations)
            {
               return reject(why, "the copy has too many iterations to be checked");
            }
         }
         copy.copiedElements += combinations;
         std::vector<uint64_t> iteration(loops.size(), 0);
         for(uint64_t n = 0; n < combinations; ++n)
         {
            int64_t offset = element.dst.offset;
            for(size_t k = 0; k < loops.size(); ++k)
            {
               offset += loops[k].second * static_cast<int64_t>(iteration[k]);
            }
            writes.emplace_back(offset, element.bytes);
            lo = std::min(lo, offset);
            hi = std::max(hi, offset + static_cast<int64_t>(element.bytes));
            for(size_t k = 0; k < loops.size(); ++k)
            {
               if(++iteration[k] < tripCounts.at(loops[k].first))
               {
                  break;
               }
               iteration[k] = 0;
            }
         }
      }
      if(hi <= lo || static_cast<uint64_t>(hi - lo) > maxRegionBytes)
      {
         return reject(why, "the copied region is too large to be checked");
      }
      std::vector<bool> covered(static_cast<size_t>(hi - lo), false);
      for(const auto& [offset, bytes] : writes)
      {
         for(uint64_t b = 0; b < bytes; ++b)
         {
            const auto index = static_cast<size_t>(offset - lo) + b;
            if(covered[index])
            {
               return reject(why, "a byte is written more than once");
            }
            covered[index] = true;
         }
      }
      if(std::find(covered.begin(), covered.end(), false) != covered.end())
      {
         return reject(why, "the written bytes do not form a contiguous region");
      }
      copy.L = L;
      copy.dstOffset = lo;
      copy.srcOffset = lo + copy.elements.front().src.offset - copy.elements.front().dst.offset;
      copy.bytes = static_cast<uint64_t>(hi - lo);
      return true;
   }

   /// The ac_channel primitive called by CB (a declaration of the ac_channel ABI seam), or None.
   bambu_ac_channel_primitives::Op channelPrimitive(const CallBase& CB)
   {
      return bambu_ac_channel_primitives::classifyFunction(CB.getCalledFunction());
   }

   /// Collects the uses of a local object outside the copy loop, following the pointer derivations (casts, GEPs, and
   /// the pointer phis of the loop). Inside the loop only the copy may use it, as destination or as source.
   template <typename CallFilter>
   bool collectUses(AllocaInst* object, const CopyLoop& copy, bool isDestination, CallFilter callFilter,
                    ObjectUses& uses, std::string* why = nullptr)
   {
      SmallPtrSet<const Instruction*, 16> copyAccesses;
      for(const auto& element : copy.elements)
      {
         copyAccesses.insert(isDestination ? static_cast<Instruction*>(element.store) :
                                             static_cast<Instruction*>(element.load));
      }
      SmallVector<Value*, 16> worklist{object};
      SmallPtrSet<Value*, 16> visited;
      visited.insert(object);
      while(!worklist.empty())
      {
         auto* V = worklist.pop_back_val();
         for(auto& U : V->uses())
         {
            auto* user = cast<Instruction>(U.getUser());
            const auto derivation = isa<GetElementPtrInst>(user) || isa<BitCastInst>(user) ||
                                    (isa<PHINode>(user) && copy.L->contains(user));
            if(derivation)
            {
               if(visited.insert(user).second)
               {
                  worklist.push_back(user);
               }
               continue;
            }
            if(copy.L->contains(user))
            {
               if(copyAccesses.count(user) &&
                  (isDestination ? U.getOperandNo() == StoreInst::getPointerOperandIndex() : isa<LoadInst>(user)))
               {
                  continue;
               }
               return reject(why, "it is used inside the copy loop by something else than the copy");
            }
            if(isLifetimeMarker(user))
            {
               continue;
            }
            if(auto* LI = dyn_cast<LoadInst>(user))
            {
               if(!LI->isSimple())
               {
                  return reject(why, "it has a volatile or atomic access");
               }
               uses.reads.push_back(user);
               continue;
            }
            if(auto* SI = dyn_cast<StoreInst>(user))
            {
               if(!SI->isSimple() || U.getOperandNo() != StoreInst::getPointerOperandIndex())
               {
                  return reject(why, transform_remarks::describeEscape(*SI, V));
               }
               uses.writes.push_back(user);
               continue;
            }
            if(auto* CB = dyn_cast<CallBase>(user))
            {
               if(!CB->isArgOperand(&U))
               {
                  return reject(why, transform_remarks::describeEscape(*CB, V));
               }
               switch(callFilter(*CB, CB->getArgOperandNo(&U)))
               {
                  case CallAccess::read:
                     uses.reads.push_back(user);
                     continue;
                  case CallAccess::write:
                     uses.writes.push_back(user);
                     continue;
                  case CallAccess::unsupported:
                  default:
                     return reject(why, transform_remarks::describeEscape(*CB, V) +
                                            ", which may write it or keep its address");
               }
            }
            return reject(why, transform_remarks::describeEscape(*user, V));
         }
      }
      return true;
   }

   /// Blocks that a path leaving `from` may cross, whole, before it enters `to`: reachable from `from` without
   /// going through `to` (any path that enters `to` reaches the end of the range in it) and able to reach `to`.
   /// `from` itself is included only when a cycle that avoids `to` leads back to it.
   SmallPtrSet<BasicBlock*, 16> blocksBetween(BasicBlock* from, BasicBlock* to)
   {
      SmallPtrSet<BasicBlock*, 16> forward;
      SmallVector<BasicBlock*, 16> worklist;
      for(auto* succ : successors(from))
      {
         if(forward.insert(succ).second)
         {
            worklist.push_back(succ);
         }
      }
      while(!worklist.empty())
      {
         auto* BB = worklist.pop_back_val();
         if(BB == to)
         {
            continue;
         }
         for(auto* succ : successors(BB))
         {
            if(forward.insert(succ).second)
            {
               worklist.push_back(succ);
            }
         }
      }
      SmallPtrSet<BasicBlock*, 16> backward;
      for(auto* pred : predecessors(to))
      {
         if(backward.insert(pred).second)
         {
            worklist.push_back(pred);
         }
      }
      while(!worklist.empty())
      {
         auto* BB = worklist.pop_back_val();
         for(auto* pred : predecessors(BB))
         {
            if(backward.insert(pred).second)
            {
               worklist.push_back(pred);
            }
         }
      }
      SmallPtrSet<BasicBlock*, 16> result;
      for(auto* BB : forward)
      {
         if(BB != to && backward.count(BB))
         {
            result.insert(BB);
         }
      }
      return result;
   }

   /// True when an instruction that may run after `start` and before the next execution of `end` (both excluded)
   /// may access, or modify when onlyMod, the memory of `loc`. The instructions in `ignored` and the lifetime markers
   /// are not considered.
   bool mayAccessBetween(Instruction* start, Instruction* end, const MemoryLocation& loc, bool onlyMod, AAResults& AA,
                         const SmallPtrSetImpl<const Instruction*>& ignored)
   {
      const auto conflicts = [&](Instruction& I) {
         if(&I == start || &I == end || ignored.count(&I) || !I.mayReadOrWriteMemory() || isLifetimeMarker(&I) ||
            isa<DbgInfoIntrinsic>(&I))
         {
            return false;
         }
         const auto modRef = AA.getModRefInfo(&I, loc);
         return onlyMod ? isModSet(modRef) : isModOrRefSet(modRef);
      };
      const auto scan = [&](BasicBlock::iterator first, BasicBlock::iterator last) {
         for(auto it = first; it != last; ++it)
         {
            if(conflicts(*it))
            {
               return true;
            }
         }
         return false;
      };
      auto* from = start->getParent();
      auto* to = end->getParent();
      if(from == to && start->comesBefore(end))
      {
         // Every path from start leaves the block through end.
         return scan(std::next(start->getIterator()), end->getIterator());
      }
      if(scan(std::next(start->getIterator()), from->end()) || scan(to->begin(), end->getIterator()))
      {
         return true;
      }
      for(auto* BB : blocksBetween(from, to))
      {
         if(scan(BB->begin(), BB->end()))
         {
            return true;
         }
      }
      return false;
   }

   /// Blocks reachable from the blocks in `worklist` (included) along `next` (successors or predecessors) without
   /// entering L.
   template <typename Next>
   SmallPtrSet<BasicBlock*, 16> reachableAvoiding(SmallVector<BasicBlock*, 16> worklist, const Loop* L, Next next)
   {
      SmallPtrSet<BasicBlock*, 16> reached(worklist.begin(), worklist.end());
      while(!worklist.empty())
      {
         auto* BB = worklist.pop_back_val();
         for(auto* other : next(BB))
         {
            if(!L->contains(other) && reached.insert(other).second)
            {
               worklist.push_back(other);
            }
         }
      }
      return reached;
   }

   /// True when an instruction that may run after the copy loop L, from `start` (the first one after it), and before
   /// an execution of `read` that does not run the copy again, may modify `loc`. A read in a cycle that avoids L runs
   /// again on the copy made before its first execution: every instruction of the cycle, the read included, counts.
   /// The instructions in `ignored` and the lifetime markers are not considered.
   bool mayModifyBeforeRead(const Loop* L, Instruction* start, Instruction* read, const MemoryLocation& loc,
                            AAResults& AA, const SmallPtrSetImpl<const Instruction*>& ignored)
   {
      const auto modifies = [&](BasicBlock::iterator first, BasicBlock::iterator last) {
         for(auto it = first; it != last; ++it)
         {
            auto& I = *it;
            if(!ignored.count(&I) && I.mayWriteToMemory() && !isLifetimeMarker(&I) && !isa<DbgInfoIntrinsic>(&I) &&
               isModSet(AA.getModRefInfo(&I, loc)))
            {
               return true;
            }
         }
         return false;
      };
      const auto succs = [](BasicBlock* BB) { return successors(BB); };
      const auto preds = [](BasicBlock* BB) { return predecessors(BB); };
      auto* startBB = start->getParent();
      auto* readBB = read->getParent();
      const auto after = reachableAvoiding({startBB}, L, succs);
      const auto before = reachableAvoiding({readBB}, L, preds);
      SmallVector<BasicBlock*, 16> readSuccs;
      for(auto* succ : successors(readBB))
      {
         if(!L->contains(succ))
         {
            readSuccs.push_back(succ);
         }
      }
      const auto readRepeats = reachableAvoiding(readSuccs, L, succs).count(readBB) != 0;
      for(auto* BB : after)
      {
         if(!before.count(BB))
         {
            continue;
         }
         const auto wholeReadBlock = BB == readBB && readRepeats;
         const auto first = BB == startBB && !wholeReadBlock ? start->getIterator() : BB->begin();
         // The read itself only reads the copy; it matters when it runs again.
         const auto last = BB == readBB && !readRepeats ? read->getIterator() : BB->end();
         if(modifies(first, last))
         {
            return true;
         }
      }
      return false;
   }

   Type* bytePointerType(LLVMContext& ctx, unsigned addressSpace)
   {
#if LLVM_VERSION_MAJOR >= 18
      return PointerType::get(ctx, addressSpace);
#else
      return Type::getInt8PtrTy(ctx, addressSpace);
#endif
   }

   /// The first point after the definition of `base` (after the allocas when it is in the entry block).
   Instruction* pointAfter(Value* base, Function& F)
   {
      Instruction* point;
      if(auto* I = dyn_cast<Instruction>(base))
      {
         point = isa<PHINode>(I) ? &*I->getParent()->getFirstInsertionPt() : I->getNextNode();
      }
      else
      {
         point = &*F.getEntryBlock().getFirstInsertionPt();
      }
      while(isa<AllocaInst>(point))
      {
         point = point->getNextNode();
      }
      return point;
   }

   /// True when the replacement of `object` by a pointer computed at `point` dominates every use of `object`.
   bool dominatesAllUses(Instruction* point, Value* object, DominatorTree& DT)
   {
      for(auto& U : object->uses())
      {
         // The new pointer is inserted right before `point`.
         if(U.getUser() != point && !DT.dominates(point, U))
         {
            return false;
         }
      }
      return true;
   }

   /// base + offset bytes, with the type of `object`, computed at `point`.
   Value* createOffsetPointer(Value* base, int64_t offset, Type* type, Instruction* point)
   {
      IRBuilder<> builder(point);
      if(!offset)
      {
         // With typed pointers, no cast at all when the types match.
         return builder.CreatePointerCast(base, type);
      }
      auto& ctx = point->getContext();
      const auto addressSpace = base->getType()->getPointerAddressSpace();
      Value* ptr = builder.CreatePointerCast(base, bytePointerType(ctx, addressSpace));
      ptr = builder.CreateGEP(Type::getInt8Ty(ctx), ptr, builder.getInt64(static_cast<uint64_t>(offset)));
      return builder.CreatePointerCast(ptr, type);
   }

   void eraseLifetimes(Value* object)
   {
      SmallVector<Value*, 8> worklist{object};
      SmallPtrSet<Value*, 8> visited;
      visited.insert(object);
      SmallVector<Instruction*, 8> markers;
      while(!worklist.empty())
      {
         auto* V = worklist.pop_back_val();
         for(auto* U : V->users())
         {
            if(isLifetimeMarker(cast<Instruction>(U)))
            {
               markers.push_back(cast<Instruction>(U));
            }
            else if((isa<BitCastInst>(U) || isa<GetElementPtrInst>(U)) && visited.insert(U).second)
            {
               worklist.push_back(U);
            }
         }
      }
      for(auto* marker : markers)
      {
         marker->eraseFromParent();
      }
   }

   bool isChannelInternal(const CallBase& CB)
   {
      return channelPrimitive(CB) != bambu_ac_channel_primitives::Op::None;
   }

   /// True when CSROA may partition the object: it is not a local object, it is the subject of a partition request
   /// (__bambu_csroa_partition__), or it is passed to a call through which a request on a parameter of the callee
   /// may reach it. CSROA rewrites the element accesses of a partitioned object, not a whole object passed to a call:
   /// the object that replaces a temporary given to a call must stay whole.
   bool mayBePartitioned(Value* base)
   {
      if(!isa<AllocaInst>(base))
      {
         return true;
      }
      SmallVector<Value*, 8> worklist{base};
      SmallPtrSet<Value*, 8> visited;
      visited.insert(base);
      while(!worklist.empty())
      {
         auto* V = worklist.pop_back_val();
         for(auto* U : V->users())
         {
            if(isa<BitCastInst>(U) || isa<GetElementPtrInst>(U) || isa<PHINode>(U) || isa<SelectInst>(U))
            {
               if(visited.insert(U).second)
               {
                  worklist.push_back(U);
               }
               continue;
            }
            if(auto* CB = dyn_cast<CallBase>(U))
            {
               if(!isLifetimeMarker(CB) && !isa<DbgInfoIntrinsic>(CB) && !isChannelInternal(*CB))
               {
                  return true;
               }
               continue;
            }
            // Its address escapes.
            if(auto* SI = dyn_cast<StoreInst>(U))
            {
               if(SI->getValueOperand() == V)
               {
                  return true;
               }
            }
         }
      }
      return false;
   }

   uint64_t allocaBytes(const AllocaInst* A, const DataLayout& DL)
   {
      if(!A->isStaticAlloca())
      {
         return 0;
      }
      const auto size = A->getAllocationSizeInBits(DL);
      return size ? size->getFixedValue() / 8 : 0;
   }

   uint64_t distance(int64_t a, int64_t b)
   {
      return a > b ? static_cast<uint64_t>(a - b) : static_cast<uint64_t>(b - a);
   }

   /// The alignment of base + offset: the one known for base, or the one that the accesses of the copy to base prove
   /// (an access at base + o with alignment A makes base + offset aligned to the common alignment of A and o - offset).
   Align replacementAlignment(const CopyLoop& copy, Value* base, int64_t offset, bool isDestination,
                              const DataLayout& DL)
   {
      auto known = commonAlignment(base->getPointerAlignment(DL), distance(offset, 0));
      for(const auto& element : copy.elements)
      {
         const auto access = isDestination ? element.store->getAlign() : element.load->getAlign();
         const auto at = isDestination ? element.dst.offset : element.src.offset;
         known = std::max(known, commonAlignment(access, distance(at, offset)));
      }
      return known;
   }

   /// Lowers to `cap` the alignment of the accesses through ptr (and the pointers derived from it).
   void capAlignment(Value* ptr, Align cap)
   {
      SmallVector<Value*, 8> worklist{ptr};
      SmallPtrSet<Value*, 8> visited;
      visited.insert(ptr);
      while(!worklist.empty())
      {
         auto* V = worklist.pop_back_val();
         for(auto& U : V->uses())
         {
            auto* user = U.getUser();
            if(auto* LI = dyn_cast<LoadInst>(user))
            {
               LI->setAlignment(std::min(LI->getAlign(), cap));
            }
            else if(auto* SI = dyn_cast<StoreInst>(user))
            {
               if(U.getOperandNo() == StoreInst::getPointerOperandIndex())
               {
                  SI->setAlignment(std::min(SI->getAlign(), cap));
               }
            }
            else if(auto* CB = dyn_cast<CallBase>(user))
            {
               // The alignment of a byval argument is the one of the copy the call makes, not a property of ptr.
               if(CB->isArgOperand(&U) && !CB->isByValArgument(CB->getArgOperandNo(&U)))
               {
                  const auto argNo = CB->getArgOperandNo(&U);
                  if(const auto align = CB->getParamAlign(argNo); align && *align > cap)
                  {
                     CB->removeParamAttr(argNo, Attribute::Alignment);
                     CB->addParamAttr(argNo, Attribute::getWithAlignment(CB->getContext(), cap));
                  }
               }
            }
            else if((isa<BitCastInst>(user) || isa<GetElementPtrInst>(user)) && visited.insert(user).second)
            {
               worklist.push_back(user);
            }
         }
      }
   }

   /// True when no call that receives ptr (or a pointer derived from it) needs it aligned beyond `cap`: the alignment
   /// of the call can be lowered (capAlignment), not the one the callee declares for its parameter. When the callee
   /// is not known, the alignment of the call stands for it.
   bool callsAcceptAlignment(Value* ptr, Align cap)
   {
      SmallVector<Value*, 8> worklist{ptr};
      SmallPtrSet<Value*, 8> visited;
      visited.insert(ptr);
      while(!worklist.empty())
      {
         auto* V = worklist.pop_back_val();
         for(auto& U : V->uses())
         {
            auto* user = U.getUser();
            if(auto* CB = dyn_cast<CallBase>(user))
            {
               if(!CB->isArgOperand(&U) || CB->isByValArgument(CB->getArgOperandNo(&U)))
               {
                  continue;
               }
               const auto argNo = CB->getArgOperandNo(&U);
               const auto* callee = CB->getCalledFunction();
               MaybeAlign required;
               if(!callee)
               {
                  required = CB->getParamAlign(argNo);
               }
               else if(argNo < callee->arg_size())
               {
                  required = callee->getParamAlign(argNo);
               }
               if(required && *required > cap)
               {
                  return false;
               }
            }
            else if((isa<BitCastInst>(user) || isa<GetElementPtrInst>(user)) && visited.insert(user).second)
            {
               worklist.push_back(user);
            }
         }
      }
      return true;
   }

   /// Drops the type-based and scoped alias information of the accesses through ptr (and the pointers derived from
   /// it): it was proven for two distinct objects, which are now one. A copy loop may copy an object of one type into
   /// an object of another (bytes, for instance): their accesses would be deemed independent.
   void dropAliasMetadata(Value* ptr)
   {
      SmallVector<Value*, 8> worklist{ptr};
      SmallPtrSet<Value*, 8> visited;
      visited.insert(ptr);
      while(!worklist.empty())
      {
         auto* V = worklist.pop_back_val();
         for(auto* U : V->users())
         {
            auto* I = cast<Instruction>(U);
            if(isa<BitCastInst>(I) || isa<GetElementPtrInst>(I) || isa<PHINode>(I) || isa<SelectInst>(I))
            {
               if(visited.insert(I).second)
               {
                  worklist.push_back(I);
               }
            }
            else if(I->mayReadOrWriteMemory())
            {
               for(const auto kind : {LLVMContext::MD_tbaa, LLVMContext::MD_tbaa_struct, LLVMContext::MD_alias_scope,
                                      LLVMContext::MD_noalias})
               {
                  I->setMetadata(kind, nullptr);
               }
            }
         }
      }
   }

   /// Replaces the local object by base + offset and drops the copy.
   bool replaceObject(CopyLoop& copy, AllocaInst* object, Value* base, int64_t offset, bool baseIsDestination,
                      Function& F, DominatorTree& DT, std::string* why = nullptr, bool dryRun = false)
   {
      auto* point = pointAfter(base, F);
      if(!dominatesAllUses(point, object, DT))
      {
         return reject(why, "the object that would replace the other one is defined after some of its uses");
      }
      // The accesses to the object assume its alignment: base + offset may guarantee less.
      const auto& DL = F.getParent()->getDataLayout();
      const auto cap = std::min(object->getAlign(), replacementAlignment(copy, base, offset, baseIsDestination, DL));
      if(!callsAcceptAlignment(object, cap))
      {
         return reject(why, "a call needs a larger alignment than the object that would replace it has");
      }
      if(dryRun)
      {
         return true;
      }
      // Built before anything is erased: point may be one of the lifetime markers or copy accesses erased below.
      auto* replacement = createOffsetPointer(base, offset, object->getType(), point);
      for(auto& element : copy.elements)
      {
         element.store->eraseFromParent();
         element.load->eraseFromParent();
      }
      copy.elements.clear();
      // The object disappears; the other one now lives across the copy: lifetime markers are only hints, drop them.
      eraseLifetimes(object);
      if(isa<AllocaInst>(base))
      {
         eraseLifetimes(base);
      }
      // Before the replacement: base may itself be the new pointer, and its own accesses keep their alignment.
      capAlignment(object, cap);
      object->replaceAllUsesWith(replacement);
      object->eraseFromParent();
      // The accesses of both objects, now all through base.
      dropAliasMetadata(base);
      return true;
   }

   /// Forwarding: the destination is a local object written only by the copy and then only read, and the source is
   /// not modified before those reads: the reads use the source.
   bool tryForwarding(CopyLoop& copy, Function& F, DominatorTree& DT, AAResults& AA, const DataLayout& DL,
                      std::string* why = nullptr, bool dryRun = false)
   {
      auto* A = dyn_cast<AllocaInst>(copy.dstBase);
      if(!A)
      {
         return reject(why, "the destination is not a local object");
      }
      if(copy.dstOffset != 0 || allocaBytes(A, DL) != copy.bytes)
      {
         return reject(why, "the copy does not fill the whole destination");
      }
      if(mayBePartitioned(copy.srcBase))
      {
         return reject(why, !isa<AllocaInst>(copy.srcBase) ?
                                "the source is not a local object (a global or a parameter)" :
                                "the source is a local object that may not stay whole - it is passed to a call, or the "
                                "array partitioning may split it");
      }
      ObjectUses uses;
      const auto callFilter = [](CallBase& CB, unsigned argNo) {
         // The channel write of ac_channel takes its payload by value: it only reads the temporary (the channel itself
         // is the first argument).
         if((channelPrimitive(CB) == bambu_ac_channel_primitives::Op::Write && argNo != 0) ||
            CB.isByValArgument(argNo) || (CB.onlyReadsMemory(argNo) && CB.doesNotCapture(argNo)))
         {
            return CallAccess::read;
         }
         return CallAccess::unsupported;
      };
      std::string useWhy;
      if(!collectUses(A, copy, true, callFilter, uses, &useWhy))
      {
         return reject(why, "the destination is used in a way that is not a read: " + useWhy);
      }
      if(!uses.writes.empty())
      {
         return reject(why, "the destination is also written outside the copy");
      }
      auto* exit = copy.L->getExitBlock();
      auto* exiting = copy.L->getExitingBlock();
      if(!exiting)
      {
         return reject(why, "the copy loop leaves from more than one block");
      }
      // The reads must happen after the copy: dominated by the edge that leaves the loop (the exit block may have
      // other predecessors).
      const BasicBlockEdge exitEdge(exiting, exit);
      auto* exitStart = &*exit->getFirstInsertionPt();
      SmallPtrSet<const Instruction*, 16> ignored;
      for(const auto& element : copy.elements)
      {
         ignored.insert(element.store);
         ignored.insert(element.load);
      }
      const auto srcLoc = MemoryLocation::getBeforeOrAfter(copy.srcBase);
      for(auto* read : uses.reads)
      {
         if(!DT.dominates(exitEdge, read->getParent()) || (read->getParent() == exit && read->comesBefore(exitStart)))
         {
            return reject(why, "the destination is read where the copy may not have run");
         }
         // Nothing may modify the source between the copy and the read, nor before the read runs again.
         if(mayModifyBeforeRead(copy.L, exitStart, read, srcLoc, AA, ignored))
         {
            return reject(why, "the source may be modified between the copy and a read of the destination");
         }
      }
      return replaceObject(copy, A, copy.srcBase, copy.srcOffset, false, F, DT, why, dryRun);
   }

   /// Stack move: the source is a local object written before the copy and dead after it: it is replaced by the
   /// destination, written in place.
   bool tryStackMove(CopyLoop& copy, Function& F, DominatorTree& DT, PostDominatorTree& PDT, AAResults& AA,
                     const DataLayout& DL, std::string* why = nullptr, bool dryRun = false)
   {
      auto* S = dyn_cast<AllocaInst>(copy.srcBase);
      if(!S)
      {
         return reject(why, "the source is not a local object");
      }
      if(copy.srcOffset != 0 || allocaBytes(S, DL) != copy.bytes)
      {
         return reject(why, "the copy does not read the whole source");
      }
      // The destination takes the place of the source: it must stay whole for CSROA (see mayBePartitioned). A
      // destination that something else writes too keeps its own object: merged with the source it would be written
      // by the writers of the source (e.g. a channel read) and by its other writers, and could neither stay in
      // registers nor have the loads of the channel read forwarded by InterfaceInfer. A small copy of an implicit
      // member is unrolled instead.
      if(mayBePartitioned(copy.dstBase))
      {
         return reject(why, !isa<AllocaInst>(copy.dstBase) ?
                                "the destination is not a local object (a global or a parameter)" :
                                "the destination is a local object that may not stay whole - it is passed to a call, "
                                "or the array partitioning may split it");
      }
      // The source becomes a part of the destination: it must lie inside it.
      const auto dstBytes = allocaBytes(cast<AllocaInst>(copy.dstBase), DL);
      if(copy.dstOffset < 0 || static_cast<uint64_t>(copy.dstOffset) > dstBytes ||
         copy.bytes > dstBytes - static_cast<uint64_t>(copy.dstOffset))
      {
         return reject(why, "the copy writes outside the destination object");
      }
      {
         ObjectUses dstUses;
         const auto anyCall = [](CallBase& CB, unsigned argNo) {
            return CB.doesNotCapture(argNo) && CB.onlyReadsMemory(argNo) ? CallAccess::read : CallAccess::write;
         };
         std::string useWhy;
         if(!collectUses(cast<AllocaInst>(copy.dstBase), copy, true, anyCall, dstUses, &useWhy))
         {
            return reject(why, "the destination: " + useWhy);
         }
         if(!dstUses.writes.empty())
         {
            return reject(why, "the destination is also written outside the copy");
         }
      }
      ObjectUses uses;
      const auto callFilter = [](CallBase& CB, unsigned argNo) {
         // The channel read and peek of ac_channel return their payload in the temporary (sret).
         const auto op = channelPrimitive(CB);
         if((op == bambu_ac_channel_primitives::Op::Read || op == bambu_ac_channel_primitives::Op::Peek) &&
            CB.paramHasAttr(argNo, Attribute::StructRet))
         {
            return CallAccess::write;
         }
         if(CB.doesNotCapture(argNo))
         {
            return CB.onlyReadsMemory(argNo) ? CallAccess::read : CallAccess::write;
         }
         return CallAccess::unsupported;
      };
      std::string useWhy;
      if(!collectUses(S, copy, false, callFilter, uses, &useWhy))
      {
         return reject(why, "the source: " + useWhy);
      }
      auto* preheader = copy.L->getLoopPreheader();
      auto* copyStart = preheader->getTerminator();
      SmallPtrSet<const Instruction*, 16> ignored;
      for(const auto& element : copy.elements)
      {
         ignored.insert(element.store);
         ignored.insert(element.load);
      }
      SmallVector<Instruction*, 16> accesses(uses.reads.begin(), uses.reads.end());
      accesses.append(uses.writes.begin(), uses.writes.end());
      for(auto* access : accesses)
      {
         ignored.insert(access);
      }
      const auto dstLoc = MemoryLocation::getBeforeOrAfter(copy.dstBase);
      for(auto* access : accesses)
      {
         // Every access runs before the copy, and the copy runs whenever it does.
         if(!DT.dominates(access, copyStart) || !PDT.dominates(preheader, access->getParent()))
         {
            return reject(why, "the source is used after the copy, or where the copy may not follow");
         }
         // A call that accesses the source may not reach the destination too: once merged, the two would be one
         // object, e.g. f(S_out, dst_in) would become f(dst, dst).
         if(isa<CallBase>(access) && isModOrRefSet(AA.getModRefInfo(access, dstLoc)))
         {
            return false;
         }
         // Nothing may access the destination between the access, which will use it, and the copy.
         if(mayAccessBetween(access, copyStart, dstLoc, false, AA, ignored))
         {
            return reject(why, "the destination is accessed between a use of the source and the copy");
         }
      }
      return replaceObject(copy, S, copy.dstBase, copy.dstOffset, true, F, DT, why, dryRun);
   }

   void report(const Function& F, const CopyLoop& copy, StringRef what)
   {
      if(CopyLoopReport)
      {
         errs() << "[CopyLoopForwarding] " << F.getName() << ": " << what << " of a copy of " << copy.bytes
                << " bytes (" << copy.copiedElements << " elements)\n";
      }
   }
} // namespace

namespace
{
   /// The remarks of a run that changes nothing: the copy loops with a local object on one side that neither the
   /// forwarding nor the stack move removes, and the copy loops of the implicit copy members that are not unrolled.
   /// The analyses of the remarks, built here and dropped at the end: taken from the analysis manager they would stay
   /// cached for the passes that follow (a scalar evolution computed for the remarks would be the one a later pass
   /// starts from), and the remarks could change what those passes do. The declaration order is the construction
   /// order.
   struct RemarkAnalyses
   {
      DominatorTree DT;
      PostDominatorTree PDT;
      LoopInfo LI;
      AssumptionCache AC;
      TargetLibraryInfoImpl TLII;
      TargetLibraryInfo TLI;
      ScalarEvolution SE;
      BasicAAResult BAA;
      ScopedNoAliasAAResult SNAA;
      TypeBasedAAResult TBAA;
      AAResults AA;

      explicit RemarkAnalyses(Function& F)
          : DT(F),
            PDT(F),
            LI(DT),
            AC(F),
            TLII(),
            TLI(TLII),
            SE(F, TLI, AC, DT, LI),
            BAA(F.getParent()->getDataLayout(), F, TLI, AC, &DT),
            SNAA(),
            TBAA(),
            AA(TLI)
      {
         // The alias analyses of the default AAManager, without the module-wide GlobalsAA.
         AA.addAAResult(BAA);
         AA.addAAResult(SNAA);
         AA.addAAResult(TBAA);
      }
   };

   void remarkKeptCopies(Function& F, unsigned maxImplicitCopyElements)
   {
      // A copy or move member itself copies between its parameters: the remarks are about the places it is inlined.
      if(F.hasFnAttribute(implicitCopyFunctionAttr))
      {
         return;
      }
      static const char* pass = "copy-loop-forwarding";
      const auto& DL = F.getParent()->getDataLayout();
      RemarkAnalyses analyses(F);
      auto& DT = analyses.DT;
      auto& PDT = analyses.PDT;
      auto& LI = analyses.LI;
      auto& SE = analyses.SE;
      auto& AA = analyses.AA;
      for(auto* L : LI.getLoopsInPreorder())
      {
         const auto implicit = hasLoopMetadata(L, implicitCopyLoopMD) && !hasLoopMetadata(L, "llvm.loop.unroll.full");
         CopyLoop copy;
         std::string notCopy;
         if(!recognizeCopyLoop(L, SE, DT, DL, copy, &notCopy))
         {
            // Once per nest of the member: its inner loops carry the same metadata.
            if(implicit && !(L->getParentLoop() && hasLoopMetadata(L->getParentLoop(), implicitCopyLoopMD)))
            {
               transform_remarks::emitForLoop(pass, &F, *L,
                                              "the loop of a copy or move member generated by the compiler is not "
                                              "unrolled: it is not a plain element-wise copy (" +
                                                  notCopy + ")");
            }
            continue;
         }
         if(isa<AllocaInst>(copy.dstBase) || isa<AllocaInst>(copy.srcBase))
         {
            std::string forwarding;
            std::string stackMove;
            if(!tryForwarding(copy, F, DT, AA, DL, &forwarding, true) &&
               !tryStackMove(copy, F, DT, PDT, AA, DL, &stackMove, true))
            {
               transform_remarks::emitForLoop(
                   pass, &F, *L,
                   "the copy of " + std::to_string(copy.bytes) + " bytes from " +
                       transform_remarks::objectName(*copy.srcBase) + " to " +
                       transform_remarks::objectName(*copy.dstBase) +
                       " stays a loop with a memory on each side; the reads cannot use the source (" + forwarding +
                       "), and the source cannot be built in place in the destination (" + stackMove + ")");
            }
         }
         if(implicit && copy.copiedElements > maxImplicitCopyElements)
         {
            transform_remarks::emitForLoop(pass, &F, *L,
                                           "the copy of " + std::to_string(copy.copiedElements) +
                                               " elements made by a copy or move member generated by the compiler "
                                               "is not unrolled: it has more elements than "
                                               "implicit-copy-unroll-max-elements (" +
                                               std::to_string(maxImplicitCopyElements) + ")");
         }
      }
   }
} // namespace

PreservedAnalyses CopyLoopForwardingPass::run(Function& F, FunctionAnalysisManager& AM)
{
   if(F.isDeclaration())
   {
      return PreservedAnalyses::all();
   }
   if(remarksOnly)
   {
      if(transform_remarks::enabled())
      {
         // Its own analyses: nothing is cached in AM, so the passes that follow see what they would without remarks.
         remarkKeptCopies(F, maxImplicitCopyElements);
      }
      return PreservedAnalyses::all();
   }
   const auto& DL = F.getParent()->getDataLayout();
   // Only instructions are removed or rewired: the CFG and the loops stay as they are.
   PreservedAnalyses PA;
   PA.preserveSet<CFGAnalyses>();
   bool changed = false;
   for(unsigned round = 0; round < maxRounds; ++round)
   {
      auto& DT = AM.getResult<DominatorTreeAnalysis>(F);
      auto& PDT = AM.getResult<PostDominatorTreeAnalysis>(F);
      auto& LI = AM.getResult<LoopAnalysis>(F);
      auto& SE = AM.getResult<ScalarEvolutionAnalysis>(F);
      auto& AA = AM.getResult<AAManager>(F);
      bool roundChanged = false;
      // Every copy loop of the function is tried in one round. A rewrite leaves the analyses of the round stale only
      // around it: the objects it copied between, whose uses it rewired, and the loop nest it emptied. The copies on
      // them wait for the next round, as the copies that a rewrite exposes, the next link of a chain.
      SmallPtrSet<const Value*, 16> rewrittenObjects;
      SmallVector<const Loop*, 16> rewrittenLoops;
      for(auto* L : LI.getLoopsInPreorder())
      {
         if(llvm::any_of(rewrittenLoops, [&](const Loop* R) { return R->contains(L) || L->contains(R); }))
         {
            continue;
         }
         CopyLoop copy;
         if(!recognizeCopyLoop(L, SE, DT, DL, copy) || rewrittenObjects.count(copy.srcBase) ||
            rewrittenObjects.count(copy.dstBase))
         {
            continue;
         }
         const Value* src = copy.srcBase;
         const Value* dst = copy.dstBase;
         const auto bytes = copy.bytes;
         const auto elements = copy.copiedElements;
         const char* how = nullptr;
         if(tryForwarding(copy, F, DT, AA, DL))
         {
            how = "forwarding";
         }
         else if(tryStackMove(copy, F, DT, PDT, AA, DL))
         {
            how = "stack move";
         }
         if(how != nullptr)
         {
            copy.bytes = bytes;
            copy.copiedElements = elements;
            report(F, copy, how);
            rewrittenObjects.insert(src);
            rewrittenObjects.insert(dst);
            rewrittenLoops.push_back(L);
            roundChanged = true;
         }
      }
      if(!roundChanged)
      {
         break;
      }
      changed = true;
      AM.invalidate(F, PA);
   }

   // The copy loops of the compiler-generated copy/move members that are still there. Not in such a member itself:
   // it is unrolled where it is inlined, if the copy is not removed there.
   if(!F.hasFnAttribute(implicitCopyFunctionAttr))
   {
      auto& DT = AM.getResult<DominatorTreeAnalysis>(F);
      auto& LI = AM.getResult<LoopAnalysis>(F);
      auto& SE = AM.getResult<ScalarEvolutionAnalysis>(F);
      for(auto* L : LI.getLoopsInPreorder())
      {
         if(!hasLoopMetadata(L, implicitCopyLoopMD) || hasLoopMetadata(L, "llvm.loop.unroll.full"))
         {
            continue;
         }
         CopyLoop copy;
         if(recognizeCopyLoop(L, SE, DT, DL, copy) && copy.copiedElements <= maxImplicitCopyElements)
         {
            // The loop was generated by the compiler: an unroll option on it is not the user's (clang gives
            // llvm.loop.unroll.disable to every loop without a pragma when unrolling is off), so it is replaced.
            for(auto* sub : L->getLoopsInPreorder())
            {
               addLoopMetadata(sub, "llvm.loop.unroll.full", "llvm.loop.unroll.");
            }
            report(F, copy, "full unroll");
            changed = true;
         }
      }
   }
   return changed ? PA : PreservedAnalyses::all();
}

PreservedAnalyses ImplicitCopyLoopMarkPass::run(Module& M, ModuleAnalysisManager&)
{
   std::set<std::string> symbols;
   pugi::xml_document doc;
   if(doc.load_file((outdirName + "/architecture.xml").c_str()))
   {
      for(const auto& f : doc.child("module").children("function"))
      {
         if(f.attribute("implicit_copy").as_bool())
         {
            symbols.insert(f.attribute("symbol").value());
         }
      }
   }
   if(symbols.empty())
   {
      return PreservedAnalyses::all();
   }
   bool changed = false;
   for(auto& F : M)
   {
      if(F.isDeclaration() || !symbols.count(F.getName().str()))
      {
         continue;
      }
      F.addFnAttr(implicitCopyFunctionAttr);
      DominatorTree DT(F);
      LoopInfo LI(DT);
      for(auto* L : LI.getLoopsInPreorder())
      {
         if(!hasLoopMetadata(L, implicitCopyLoopMD))
         {
            addLoopMetadata(L, implicitCopyLoopMD);
         }
      }
      changed = true;
   }
   if(!changed)
   {
      return PreservedAnalyses::all();
   }
   // Only metadata and attributes changed.
   PreservedAnalyses PA;
   PA.preserveSet<CFGAnalyses>();
   return PA;
}
#endif
