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
 * @file TransformRemarks.hpp
 * @brief Remarks on the transformations of the customSROA plugin that were tried and not applied.
 *
 * Off by default: -panda-transform-remarks enables them, and bambu passes it at verbosity 4 or higher. Each remark is
 * one line on the error output of the compiler, in the form of the compiler diagnostics:
 *
 *    [<file>:<line>[:<col>]: ]remark: <transformation>: in function '<function>': <what>: <why>[; <hint>]
 *
 * The location comes from the debug information of the IR, when there is any; otherwise the function and the object
 * name the place. The same line is printed once.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */
#ifndef BAMBU_TRANSFORM_REMARKS_HPP
#define BAMBU_TRANSFORM_REMARKS_HPP

#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"

#include <string>

namespace llvm
{
   class Function;
   class GlobalVariable;
   class Instruction;
   class Loop;
   class User;
   class Value;

   namespace transform_remarks
   {
      /// True when -panda-transform-remarks is set.
      bool enabled();

      /// The name of F as written in the source: demangled, with its parameter types.
      std::string functionName(const Function& F);

      /// The name of an object as the user knows it: a global (a function-scope static is shown with its function), a
      /// named local object, a parameter, or a description of an unnamed local object.
      std::string objectName(const Value& V);

      /// What a user of a pointer does with it, as the reason why the pointer escapes: "it is passed to 'f'", "its
      /// address is stored to memory", and so on.
      std::string describeEscape(const User& U, const Value* pointer = nullptr);

      /// The first instruction that uses V, directly or through constant expressions: where a use by a constant
      /// expression is located. Null when there is none.
      const Instruction* firstInstruction(const Value& V);

      /// True when U is a call to llvm.memcpy, llvm.memmove or llvm.memset: a copy or an initialization of the whole
      /// object, for a struct assignment for example.
      bool isWholeCopy(const User& U);

      /// Prints the remark of the transformation pass (a short name, as static-state-promotion) about F, located at
      /// the debug location of at, or of F, when they have one.
      void emit(StringRef pass, const Function* F, const Instruction* at, const Twine& message);

      /// Same, located at the debug location of the global G when it has one (F and at come first).
      void emitForGlobal(StringRef pass, const GlobalVariable& G, const Function* F, const Instruction* at,
                         const Twine& message);

      /// Same, located at the start of the loop L when the IR has debug information.
      void emitForLoop(StringRef pass, const Function* F, const Loop& L, const Twine& message);
   } // namespace transform_remarks
} // namespace llvm

#endif
