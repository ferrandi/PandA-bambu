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
 * @file StaticStatePromotionPass.hpp
 * @brief Promotion to registers of the internal static scalars accessed in a loop nest.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#ifndef BAMBU_STATIC_STATE_PROMOTION_PASS_HPP
#define BAMBU_STATIC_STATE_PROMOTION_PASS_HPP

#include "llvm/Config/llvm-config.h"

#if LLVM_VERSION_MAJOR >= 13
#include "llvm/IR/Function.h"
#include "llvm/IR/PassManager.h"

#include <string>
#include <vector>

namespace llvm
{
   /// A streaming kernel keeps its state in function-scope statics: the position counters of the hls4ml line buffers
   /// (pX, pY, sX, sY in compute_output_buffer_2d) are loaded at the start of every pixel and stored, in one branch
   /// or another, at its end. Once the kernel is inlined in the pixel loop, each static is a memory with a
   /// store-to-load recurrence across the iterations, which bounds the initiation interval of the loop to the
   /// distance between the load and the last store.
   ///
   /// LICM's scalar promotion does not apply: the stores are conditional, and LICM promotes a conditional store
   /// only for an object no other thread can see, never for a global.
   ///
   /// This pass promotes such a static across a loop nest: it is loaded once in the preheader, carried from one
   /// iteration to the next in registers (the SSA updater adds the phis, so the value of an iteration that skips a
   /// store is the one it had, as G = c ? v : G), and stored back on the exits reached after a store: a flag carried
   /// the same way says whether the path stored, and an exit that may be reached either way gets a conditional
   /// store. The static keeps its value from one call of the function to the next, and the loop never writes it on
   /// a path where the original program did not. The load before the loop may read it on such a path; its value is
   /// only used where the loop read the static. Within the loop, no other thread can see the static between two
   /// accesses without a data race: the loop has no fence, no atomic instruction and no call that may synchronize.
   ///
   /// A global qualifies when:
   /// - it has local linkage, is not constant, not thread-local and not externally initialized;
   /// - its only users are simple (non-volatile, non-atomic) loads and stores at offset 0, all as the same integer,
   ///   floating point or pointer type, no larger than the object, all in this function: its address is never
   ///   taken, so no other pointer can reach it. The address may go through zero-offset GEPs and bitcasts: a bank of an
   ///   array partitioned by CSROA keeps the element in singleton wrappers ([1 x %class.ac_fixed]), and the window of a
   ///   line buffer (kernel_data in hls4ml) is such a set of banks, shifted at every pixel;
   /// - the loop stores it at least once.
   /// The loop is the outermost one of its nest that qualifies, so that the static is stored back once, after the
   /// whole nest, and not at the end of every iteration of an outer loop: such stores between the loops would keep
   /// the nest from being flattened (the pixel loop of a line buffer inside the loop over the rows).
   /// A loop qualifies when it is in simplified form (preheader and dedicated exits), has no fence and no atomic
   /// instruction, in its nested loops too, and every call in it can only access argument or inaccessible memory, or
   /// no memory at all, and does not unwind: the channel seams (memory(argmem: ...)) and the intrinsics. Such a call
   /// cannot reach a global whose address is never taken, and the loop is left only through its exits. A call must
   /// also be nosync, since a lock only touches its argument, except the intrinsics that copy or mark memory and, when
   /// the function runs as one instance, the channel seams: the other end of a channel is then another process, which
   /// cannot access a static used only by this function. The function runs as one instance when it is a top function,
   /// or has no caller in the module, or one call site in a function that runs as one instance, and its address is
   /// never taken: two call sites may be two concurrent processes of a dataflow region, which would share the static
   /// and could synchronize through a channel. In a module linked with others afterwards, the functions below the top
   /// must also be local. The array partitioning requests (__bambu_csroa_partition__) are markers, not executed.
   struct StaticStatePromotionPass : public PassInfoMixin<StaticStatePromotionPass>
   {
      /// partial_module: the module is linked with other files afterwards, which may call its functions.
      /// top_functions: the top functions, as a comma-separated list of names (-panda-TFN-csroa).
      explicit StaticStatePromotionPass(bool _partial_module = false, const std::string& top_functions = "")
          : partial_module(_partial_module)
      {
         std::string::size_type start = 0;
         for(auto end = top_functions.find(','); start < top_functions.size(); end = top_functions.find(',', start))
         {
            const auto name = top_functions.substr(start, end == std::string::npos ? end : end - start);
            if(!name.empty())
            {
               top_names.push_back(name);
            }
            start = end == std::string::npos ? top_functions.size() : end + 1;
         }
      }

      PreservedAnalyses run(Function& F, FunctionAnalysisManager& AM);

    private:
      bool partial_module;
      std::vector<std::string> top_names;
   };
} // namespace llvm
#endif

#endif
