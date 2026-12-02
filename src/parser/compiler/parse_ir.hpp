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
 *   Copyright (C) 2004-2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file parse_ir.hpp
 *
 * Declaration of the function that parses the IR from a file.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 */
#ifndef PARSE_IR_HPP
#define PARSE_IR_HPP

#include "custom_set.hpp"
#include "refcount.hpp"

#include <string>

CONSTREF_FORWARD_DECL(Parameter);
REF_FORWARD_DECL(ir_manager);

/**
 * Function that parse the dump of front-end plugin.
 *
 * @param Param is the set of input parameters
 * @param f the input file name
 * @return the IR manager associated to the parsed file.

*/
ir_managerRef ParseIRFile(const ParameterConstRef& Param, const std::string& f);

/**
 * Extract the objects contained in the given archives and merge their IR into an IR manager.
 *
 * Each archive is extracted in a private directory, so that members with the same name in different archives are all
 * preserved. Objects are merged following the sorted archive paths and then the member name order, which keeps the IR
 * node numbering independent of the extraction timing and of the container iteration order.
 *
 * @param Param is the set of input parameters
 * @param archive_files is the set of archives to be loaded
 * @param TM is the IR manager the objects are merged into
 * @param debug_level is the debug level of the caller
 */
void MergeIRArchiveFiles(const ParameterConstRef& Param, const CustomSet<std::string>& archive_files,
                         const ir_managerRef& TM, int debug_level);

#endif
