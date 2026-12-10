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
 * @file StaticFieldSplitPass.hpp
 * @brief Split of the internal aggregates of structs into one object per field.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#ifndef BAMBU_STATIC_FIELD_SPLIT_PASS_HPP
#define BAMBU_STATIC_FIELD_SPLIT_PASS_HPP

#include "llvm/Config/llvm-config.h"

#if LLVM_VERSION_MAJOR >= 13
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"

namespace llvm
{
   /// An internal global that holds structs is one memory for bambu, whatever field an access reaches. A circular
   /// buffer { T data[N]; unsigned ptr; } (the ap_shift_reg of the hls4ml line buffers) then puts its head index in
   /// the memory of its data: every shift loads and stores both in one memory, which bounds the initiation interval
   /// of the loop that shifts it to the number of accesses over the number of ports, and the head index, which is a
   /// scalar recurrence, stays in memory instead of a register. The same holds for any array of records whose
   /// fields are accessed separately (s[i].x, s[j].v): one memory, one set of ports, for independent data.
   ///
   /// This pass replaces such a global with one global per field ("struct of arrays"): a field keeps the array
   /// dimensions of the structs that contain it, so s[i].f becomes s.f[i] and [M x { [N x T], i32 }] becomes
   /// [M x [N x T]] and [M x i32]. A field that is a scalar and is only accessed with constant indices (the head
   /// index of an array of line buffers once the loops over them are unrolled) is also split into one global per
   /// element, up to panda-static-field-split-max-scalars elements, so that StaticStatePromotionPass can carry it in
   /// a register. A field never accessed is dropped.
   ///
   /// A struct is split only when no access reads or writes it as a whole: a struct loaded or stored whole (and so
   /// everything inside it) stays one object. The global is split only when this gives at least two objects.
   ///
   /// A global qualifies when it has local linkage, is not thread-local, not externally initialized, has no section,
   /// and its address never escapes: every user, through GEPs and pointer casts, is a simple (non-volatile,
   /// non-atomic) load or store of one position of the aggregate. A call, a phi, a select, a comparison or a store of
   /// the address, an access that straddles two fields, or a GEP that cannot be mapped onto the type of the global
   /// leaves the global alone. A GEP with a constant offset is mapped by the address it computes, through the data
   /// layout, whatever its source type (the byte offsets of opaque pointers); one with variable indices through its
   /// typed indices, where a constant index outside its array or a variable byte offset leaves the global alone. An
   /// address reached through a positive byte offset is also one past the end of the element before it (s.a + 4 is
   /// the start of s.b): from there, a first index not known to be non-negative leaves the global alone too. Every
   /// rewritten access keeps its alignment only as far as the new layout guarantees it.
   ///
   /// A variable index is assumed to stay in its array, as the source language requires, with one exception that
   /// the IR does not preserve: LLVM folds pointer arithmetic across the end of an array into an index of what follows
   /// (s.a + 4 becomes &s.b[0], and (s.a + 4)[-k] becomes s.b[-k]). When an element of the type of an array can end
   /// right before it in the global, a variable index into it must be known not to be negative, or the global is left
   /// alone.
   struct StaticFieldSplitPass : public PassInfoMixin<StaticFieldSplitPass>
   {
      PreservedAnalyses run(Module& M, ModuleAnalysisManager& AM);
   };
} // namespace llvm
#endif

#endif
