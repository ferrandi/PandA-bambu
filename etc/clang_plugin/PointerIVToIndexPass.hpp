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
#ifndef BAMBU_POINTER_IV_TO_INDEX_PASS_HPP
#define BAMBU_POINTER_IV_TO_INDEX_PASS_HPP

#include "llvm/IR/Function.h"

struct ArrPartCtx;

namespace llvm
{
   class LoopInfo;

   /// Turn a loop-carried pointer walking an object (`*(res++)`, which SROA promotes to
   /// `p = phi T* [start, preheader], [gep T, p, C, latch]`) back into `start` + an integer
   /// index of the DataLayout index type, the way Vitis' "Eliminate pointer selection" does.
   /// CSROA can only partition accesses expressed as GEPs from the object itself: `p` is
   /// replaced by `gep T, start, idx`, and the GEPs chained on it are flattened by GEPChainFoldPass.
   /// Only pointers rooted at a partitioned memory (isPartitionedMemory) are rewritten.
   /// Returns whether F changed.
   ///
   /// It is called by CustomSROA::exec once the partition schemes are diffused, so it needs their context.
   bool runPointerIVToIndex(Function& F, LoopInfo& LI, ArrPartCtx& arrPartCtx);
} // namespace llvm

#endif // BAMBU_POINTER_IV_TO_INDEX_PASS_HPP
