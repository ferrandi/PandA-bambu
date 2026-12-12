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
 * @brief Promotion to registers of the internal static scalars accessed in an innermost loop.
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
   /// This pass promotes such a static across an innermost loop: it is loaded once in the preheader, carried from one
   /// iteration to the next in registers (the SSA updater adds the phis, so the value of an iteration that skips a
   /// store is the one it had, as G = c ? v : G), and stored back on every exit edge. The static keeps its value
   /// from one call of the function to the next. Storing on the exits also when no iteration wrote is correct when
   /// a single thread runs the function, as in hardware. A loop that synchronizes with other threads, through a
   /// fence or an atomic access, is left as it is.
   ///
   /// A global qualifies when:
   /// - it has local linkage, is not constant, not thread-local and not externally initialized;
   /// - its only users are simple (non-volatile, non-atomic) loads and stores at offset 0, all as the same integer,
   ///   floating point or pointer type, no larger than the object, all in this function: its address is never
   ///   taken, so no other pointer can reach it. The address may go through zero-offset GEPs and bitcasts: a bank of an
   ///   array partitioned by CSROA keeps the element in singleton wrappers ([1 x %class.ac_fixed]), and the window of a
   ///   line buffer (kernel_data in hls4ml) is such a set of banks, shifted at every pixel;
   /// - the loop stores it at least once.
   /// A loop qualifies when it is innermost, in simplified form (preheader and dedicated exits), has no fence and no
   /// atomic instruction, and every call in it can only access argument or inaccessible memory, or no memory at all,
   /// and does not unwind: the channel seams (memory(argmem: ...)) and the intrinsics. Such a call cannot reach a
   /// global whose address is never taken, and the loop is left only through its exits. A call to a function with a
   /// body, or through a pointer, must also be nosync: the function could take a lock on its argument. The array
   /// partitioning requests (__bambu_csroa_partition__) are markers, not executed.
   struct StaticStatePromotionPass : public PassInfoMixin<StaticStatePromotionPass>
   {
      PreservedAnalyses run(Function& F, FunctionAnalysisManager& AM);
   };
} // namespace llvm
#endif

#endif
