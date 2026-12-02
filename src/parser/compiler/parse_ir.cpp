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
 * @file parse_ir.cpp
 * @brief Implementation of the IR parsing interface function.
 *
 * Implementation of the function that parses IR from a file.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 */
#include "parse_ir.hpp"

#include "Parameter.hpp"
#include "dbgPrintHelper.hpp"
#include "exceptions.hpp"
#include "fileIO.hpp"
#include "ir_manager.hpp"
#include "refcount.hpp"
#include "string_manipulation.hpp"
#include "utility.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

// exit_code is stored in bambu.cpp
extern int exit_code;
extern ir_managerRef ir_parseY(const ParameterConstRef Param, std::string fn);

ir_managerRef ParseIRFile(const ParameterConstRef& Param, const std::string& f)
{
   try
   {
      return ir_parseY(Param, f);
   }
   catch(const char* msg)
   {
      std::cerr << msg << std::endl;
   }
   catch(const std::string& msg)
   {
      std::cerr << msg << std::endl;
   }
   catch(...)
   {
      std::cerr << "unknown exception" << std::endl;
   }
   THROW_ERROR_CODE(exit_code, "Error in IR parsing");
   return ir_managerRef();
}

void MergeIRArchiveFiles(const ParameterConstRef& Param, const CustomSet<std::string>& archive_files,
                         const ir_managerRef& TM, int DEBUG_PARAMETER(debug_level))
{
   const auto temp_path = Param->getOption<std::filesystem::path>(OPT_output_temporary_directory) / "archives";
   std::filesystem::create_directories(temp_path);
   // The merge order determines the IR node ids: do not depend on the iteration order of CustomSet, which is not
   // stable across processes when unordered containers are enabled.
   std::vector<std::string> sorted_archive_files(archive_files.begin(), archive_files.end());
   std::sort(sorted_archive_files.begin(), sorted_archive_files.end());
   std::vector<std::filesystem::path> archive_dirs;
   std::string command = "cd " + temp_path.string() + "\n";
   for(const auto& archive_file : sorted_archive_files)
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Reading " + archive_file);
      if(!std::filesystem::exists(archive_file))
      {
         THROW_ERROR("File " + archive_file + " does not exist");
      }
      // Archives are extracted concurrently and different archives may contain members with the same name (e.g.,
      // isnan.o in libbambu and libsoftfloat): a shared directory would keep only the member written last. The index
      // alone names the directory, so long archive names cannot exceed NAME_MAX.
      const auto archive_dir = temp_path / STR(archive_dirs.size());
      std::filesystem::create_directories(archive_dir);
      command += " (cd " + archive_dir.filename().string() + " && ar x " +
                 std::filesystem::absolute(archive_file).lexically_proximate(archive_dir).string() +
                 ") || touch error &\n";
      archive_dirs.push_back(archive_dir);
   }
   command += " wait\n if [ -e \"error\" ]; then exit -1; fi";
   if(IsError(PandaSystem(Param, command)))
   {
      THROW_ERROR("ar returns an error during archive extraction.");
   }
   std::vector<std::filesystem::path> extracted_objects;
   for(const auto& archive_dir : archive_dirs)
   {
      std::vector<std::filesystem::path> archive_objects;
      for(const auto& entry : std::filesystem::directory_iterator{archive_dir})
      {
         const auto fileExtension = entry.path().extension().string();
         if(fileExtension == ".o" || fileExtension == ".O")
         {
            archive_objects.emplace_back(entry.path());
         }
      }
      std::sort(archive_objects.begin(), archive_objects.end());
      extracted_objects.insert(extracted_objects.end(), archive_objects.begin(), archive_objects.end());
   }
   // A single batch merge gives the same IR as merging the objects one at a time in this order, but it does not
   // rescan the whole (growing) IR manager at every object, which made library loading quadratic.
   auto next_object = extracted_objects.cbegin();
   TM->merge_ir_managers([&]() -> ir_managerRef {
      if(next_object == extracted_objects.cend())
      {
         return nullptr;
      }
      const auto& object_path = *next_object++;
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Loading " + object_path.string());
      return ParseIRFile(Param, object_path.string());
   });
   if(!Param->getOption<bool>(OPT_no_clean))
   {
      std::filesystem::remove_all(temp_path);
   }
}
