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
 * @file VHDL_writer.cpp
 * @brief This class implements the methods to write VHDL descriptions.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 * @author Marco Lattuada <marco.lattuada@polimi.it>
 *
 */
#include "VHDL_writer.hpp"

#include "FSMInfo.hpp"
#include "HDL_manager.hpp"
#include "NP_functionality.hpp"
#include "Parameter.hpp"
#include "dbgPrintHelper.hpp"
#include "exceptions.hpp"
#include "indented_output_stream.hpp"
#include "string_manipulation.hpp"
#include "structural_objects.hpp"
#include "technology_node.hpp"
#include <algorithm>
#include <boost/algorithm/string.hpp>
#include <boost/range/adaptor/reversed.hpp>
#include <boost/tokenizer.hpp>
#include <fstream>
#include <functional>
#include <iosfwd>
#include <utility>

const std::set<std::string> VHDL_writer::keywords = {
    "ABS",          "ACCESS",     "AFTER",   "ALIAS",     "ALL",       "AND",
    "ARCHITECTURE", "ARRAY",      "ASSERT",  "ATTRIBUTE", "BEGIN",     "BLOCK",
    "BODY",         "BUFFER",     "BUS",     "CASE",      "COMPONENT", "CONFIGURATION",
    "CONSTANT",     "DISCONNECT", "DOWNTO",  "ELSE",      "ELSIF",     "END",
    "ENTITY",       "EXIT",       "FILE",    "FOR",       "FUNCTION",  "GENERATE",
    "GENERIC",      "GROUP",      "GUARDED", "IF",        "IMPURE",    "IN",
    "INERTIAL",     "INOUT",      "IS",      "LABEL",     "LIBRARY",   "LINKAGE",
    "LITERAL",      "LOOP",       "MAP",     "MOD",       "NAND",      "NEW",
    "NEXT",         "NOR",        "NOT",     "NULL",      "OF",        "ON",
    "OPEN",         "OR",         "OTHERS",  "OUT",       "PACKAGE",   "PORT",
    "POSTPONED",    "PROCEDURE",  "PROCESS", "PURE",      "RANGE",     "RECORD",
    "REGISTER",     "REJECT",     "REM",     "RETURN",    "ROL",       "ROR",
    "SELECT",       "SEVERITY",   "SIGNAL",  "SHARED",    "SLA",       "SLI",
    "SRA",          "SRL",        "SUBTYPE", "THEN",      "TO",        "TRANSPORT",
    "TYPE",         "UNAFFECTED", "UNITS",   "UNTIL",     "USE",       "VARIABLE",
    "WAIT",         "WHEN",       "WHILE",   "WITH",      "XNOR",      "XOR"};

VHDL_writer::VHDL_writer(const technology_managerConstRef _TM, const ParameterConstRef _parameters)
    : language_writer(STD_OPENING_CHAR, STD_OPENING_CHAR, _parameters), TM(_TM)
{
   debug_level = parameters->get_class_debug_level(GET_CLASS(*this));
}

void VHDL_writer::write_comment(const std::string& comment_string)
{
   indented_output_stream->Append("-- " + comment_string);
}

std::string VHDL_writer::type_converter(structural_type_descriptorRef Type)
{
   switch(Type->type)
   {
      case structural_type_descriptor::BOOL:
      {
         return "std_logic";
      }
      case structural_type_descriptor::INT:
      {
         return "signed";
      }
      case structural_type_descriptor::UINT:
      {
         return "unsigned";
      }
      case structural_type_descriptor::REAL:
      {
         return "std_logic_vector";
      }
      case structural_type_descriptor::USER:
      {
         THROW_ERROR("USER type not yet supported");
         break;
      }
      case structural_type_descriptor::VECTOR_BOOL:
      {
         return "std_logic_vector";
      }
      case structural_type_descriptor::VECTOR_INT:
      case structural_type_descriptor::VECTOR_UINT:
      case structural_type_descriptor::VECTOR_REAL:
      {
         return "std_logic_vector";
      }
      case structural_type_descriptor::VECTOR_USER:
      {
         THROW_ERROR("VECTOR_USER type not yet supported");
         break;
      }
      case structural_type_descriptor::OTHER:
      {
         return Type->id_type;
      }
      case structural_type_descriptor::UNKNOWN:
      default:
         THROW_UNREACHABLE("");
   }
   return "";
}

std::string VHDL_writer::type_converter_size(const structural_objectRef& cir)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---type_converter_size of " + cir->get_path());
   structural_type_descriptorRef Type = cir->get_typeRef();
   const structural_objectRef Owner = cir->get_owner();
   auto* mod = GetPointer<module_o>(Owner);
   std::string port_name = cir->get_id();
   bool specialization_string = false;
   // std::cerr << "cir: " << cir->get_id() << " " << GetPointer<port_o>(cir)->size_parameter << std::endl;
   if(mod)
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---owner is " + cir->get_path());
      const NP_functionalityRef& np = mod->get_NP_functionality();
      if(np)
      {
         std::vector<std::pair<std::string, structural_objectRef>> library_parameters;
         mod->get_NP_library_parameters(Owner, library_parameters);
         for(const auto& library_parameter : library_parameters)
         {
            if(port_name == library_parameter.first)
            {
               specialization_string = true;
            }
         }
      }
   }
   switch(Type->type)
   {
      case structural_type_descriptor::BOOL:
      {
         if(cir->get_kind() == port_vector_o_K)
         {
            if(specialization_string)
            {
               return "((" + (PORTSIZE_PREFIX + port_name) + "*" + (BITSIZE_PREFIX + port_name) + ")-1 downto 0) ";
            }
            else
            {
               const auto& port_vector = GetPointer<port_o>(cir);
               return " (" + STR(port_vector->get_ports_size() - 1) + " downto 0)";
            }
         }
         else
         {
            return "";
         }
      }
      case structural_type_descriptor::INT:
      case structural_type_descriptor::UINT:
      case structural_type_descriptor::REAL:
      {
         if(!GetPointer<port_o>(cir) or !GetPointer<port_o>(cir)->get_reverse())
         {
            if(GetPointer<port_o>(cir) && GetPointer<port_o>(cir)->size_parameter.size())
            {
               return " (" + (GetPointer<port_o>(cir)->size_parameter) + "-1 downto 0)";
            }
            else if(specialization_string)
            {
               return " (" + (HDL_manager::convert_to_identifier(BITSIZE_PREFIX + port_name)) + "-1 downto 0)";
            }
            else
            {
               return " (" + std::to_string(Type->size - 1) + " downto 0)";
            }
         }
         else
         {
            if(GetPointer<port_o>(cir) && GetPointer<port_o>(cir)->size_parameter.size())
            {
               return " (0 to " + (GetPointer<port_o>(cir)->size_parameter) + "-1)";
            }
            else if(specialization_string)
            {
               return " (0 to " + (HDL_manager::convert_to_identifier(BITSIZE_PREFIX + port_name)) + "-1)";
            }
            else
            {
               return " (0 to " + std::to_string(Type->size - 1) + ")";
            }
         }
      }
      case structural_type_descriptor::USER:
      {
         THROW_ERROR("USER type not yet supported");
         break;
      }
      case structural_type_descriptor::VECTOR_BOOL:
      {
         if(specialization_string)
         {
            if(cir->get_kind() == port_vector_o_K)
            {
               auto lsb = GetPointer<port_o>(cir)->get_lsb();
               return "((" + (PORTSIZE_PREFIX + port_name) + "*" + (BITSIZE_PREFIX + port_name) + ")+(" +
                      std::to_string(static_cast<int>(lsb) - 1) + ") downto " + std::to_string(lsb) + ") ";
            }
            else
            {
               return "(" + (BITSIZE_PREFIX + port_name) + "-1 downto 0) ";
            }
         }
         else
         {
            if(cir->get_kind() == signal_vector_o_K)
            {
               const structural_objectRef first_sig = GetPointer<signal_o>(cir)->get_signal(0);
               structural_type_descriptorRef Type_fs = first_sig->get_typeRef();
               auto n_sign = GetPointer<signal_o>(cir)->get_signals_size();
               auto size_fs = Type_fs->vector_size > 0 ? Type_fs->size * Type_fs->vector_size : Type_fs->size;
               auto lsb = GetPointer<signal_o>(cir)->get_lsb();
               auto msb = size_fs * n_sign + lsb;

               return "(" + std::to_string(static_cast<int>(msb) - 1) + " downto " + std::to_string(lsb) + ") ";
            }
            else if(cir->get_kind() == port_vector_o_K)
            {
               auto lsb = GetPointer<port_o>(cir)->get_lsb();
               auto n_ports = GetPointer<port_o>(cir)->get_ports_size();
               const structural_objectRef first_port = GetPointer<port_o>(cir)->get_port(0);
               const auto Type_fp = first_port->get_typeRef();
               auto size_fp = Type_fp->vector_size > 0 ? Type_fp->size * Type_fp->vector_size : Type_fp->size;
               auto msb = size_fp * n_ports + lsb;
               return "(" + std::to_string(static_cast<int>(msb) - 1) + " downto " + std::to_string(lsb) + ") ";
            }
            if(Type->vector_size > 1 && Type->size == 1)
            {
               return "(" + std::to_string(static_cast<int>(Type->vector_size) - 1) + " downto 0) ";
            }
            else if(Type->vector_size == 1 && Type->size == 1)
            {
               return "(0 downto 0)";
            }
            else if(Type->vector_size == 0 && Type->size != 0)
            {
               return "(" + std::to_string(static_cast<int>(Type->size) - 1) + " downto 0) ";
            }
            else
            {
               THROW_ERROR("Not completely specified: " + port_name);
            }
         }
         break;
      }
      case structural_type_descriptor::VECTOR_INT:
      case structural_type_descriptor::VECTOR_UINT:
      case structural_type_descriptor::VECTOR_REAL:
      {
         if(GetPointer<port_o>(cir) and specialization_string)
         {
            return " (" + HDL_manager::convert_to_identifier(BITSIZE_PREFIX + port_name) + "*" +
                   HDL_manager::convert_to_identifier(NUM_ELEM_PREFIX + port_name) + "-1 downto 0)";
         }
         else
         {
            return "(" + STR(GET_TYPE_SIZE(cir) - 1) + " downto 0)";
         }
      }
      case structural_type_descriptor::VECTOR_USER:
      {
         THROW_UNREACHABLE("");
         break;
      }
      case structural_type_descriptor::OTHER:
      {
         return Type->id_type;
      }
      case structural_type_descriptor::UNKNOWN:
      default:
         THROW_ERROR("Not initialized type");
   }
   return "";
}

std::string VHDL_writer::may_slice_string(const structural_objectRef& cir)
{
   structural_type_descriptorRef Type = cir->get_typeRef();
   const structural_objectRef Owner = cir->get_owner();
   auto* mod = GetPointer<module_o>(Owner);
   std::string port_name = cir->get_id();
   bool specialization_string = false;
   if(mod)
   {
      const NP_functionalityRef& np = mod->get_NP_functionality();
      if(np)
      {
         std::vector<std::pair<std::string, structural_objectRef>> library_parameters;
         mod->get_NP_library_parameters(Owner, library_parameters);
         for(const auto& library_parameter : library_parameters)
         {
            if(port_name == library_parameter.first)
            {
               specialization_string = true;
            }
         }
      }
   }
   switch(Type->type)
   {
      case structural_type_descriptor::BOOL:
      {
         if(Owner->get_kind() == port_vector_o_K)
         {
            return "(" + GetPointer<port_o>(cir)->get_id() + ")";
         }
         else
         {
            return "";
         }
      }
      case structural_type_descriptor::USER:
      {
         Type->print(std::cerr);
         THROW_ERROR("USER type not yet supported");
         break;
      }
      case structural_type_descriptor::INT:
      case structural_type_descriptor::UINT:
      case structural_type_descriptor::REAL:
      case structural_type_descriptor::VECTOR_BOOL:
      {
         if(specialization_string)
         {
            if(Owner->get_kind() == port_vector_o_K)
            {
               auto lsb = GetPointer<port_o>(Owner)->get_lsb();
               return "(((" + GetPointer<port_o>(cir)->get_id() + "+1)*" + (BITSIZE_PREFIX + port_name) + ")+(" +
                      std::to_string(static_cast<int>(lsb) - 1) + ") downto (" + GetPointer<port_o>(cir)->get_id() +
                      "*" + (BITSIZE_PREFIX + port_name) + ")+" + std::to_string(lsb) + ")";
            }
            else
            {
               return "";
            }
         }
         else
         {
            if(Owner->get_kind() == port_vector_o_K)
            {
               structural_type_descriptorRef Type_fp = cir->get_typeRef();
               auto size_fp = Type_fp->vector_size > 0 ? Type_fp->size * Type_fp->vector_size : Type_fp->size;
               auto lsb = GetPointer<port_o>(Owner)->get_lsb();
               return "(" +
                      std::to_string((1 + std::stoi(GetPointer<port_o>(cir)->get_id())) * static_cast<int>(size_fp) +
                                     static_cast<int>(lsb) - 1) +
                      " downto " +
                      std::to_string((std::stoi(GetPointer<port_o>(cir)->get_id())) * static_cast<int>(size_fp) +
                                     static_cast<int>(lsb)) +
                      ")";
            }
            else
            {
               return "";
            }
         }
         break;
      }
      case structural_type_descriptor::VECTOR_UINT:
      case structural_type_descriptor::VECTOR_INT:
      case structural_type_descriptor::VECTOR_REAL:
      {
         if(specialization_string)
         {
            if(Owner->get_kind() == port_vector_o_K)
            {
               auto lsb = GetPointer<port_o>(Owner)->get_lsb();
               return "(((" + GetPointer<port_o>(cir)->get_id() + "+1)*" + (BITSIZE_PREFIX + port_name) + "*" +
                      (NUM_ELEM_PREFIX + port_name) + ")+(" + std::to_string(static_cast<int>(lsb) - 1) + ") downto (" +
                      GetPointer<port_o>(cir)->get_id() + "*" + (BITSIZE_PREFIX + port_name) + "*" +
                      (NUM_ELEM_PREFIX + port_name) + ")+" + std::to_string(lsb) + ")";
            }
            else
            {
               return "";
            }
         }
         else
         {
            if(Owner->get_kind() == port_vector_o_K)
            {
               structural_type_descriptorRef Type_fp = cir->get_typeRef();
               auto size_fp = Type_fp->vector_size > 0 ? Type_fp->size * Type_fp->vector_size : Type_fp->size;
               auto lsb = GetPointer<port_o>(Owner)->get_lsb();
               return "(" +
                      std::to_string((1 + std::stoi(GetPointer<port_o>(cir)->get_id())) * static_cast<int>(size_fp) +
                                     static_cast<int>(lsb) - 1) +
                      " downto " +
                      std::to_string((std::stoi(GetPointer<port_o>(cir)->get_id())) * static_cast<int>(size_fp) +
                                     static_cast<int>(lsb)) +
                      ")";
            }
            else
            {
               return "";
            }
         }
         break;
      }
      case structural_type_descriptor::OTHER:
      case structural_type_descriptor::VECTOR_USER:
      {
         THROW_ERROR("VECTOR_USER type not yet supported");
         break;
      }
      case structural_type_descriptor::UNKNOWN:
      default:
         THROW_ERROR("Not initialized type");
   }
   return "";
}

static std::string getConstantStringValue(const structural_objectConstRef object_bounded)
{
   auto* con = GetPointerS<const constant_o>(object_bounded);
   auto orig_value = con->get_value();
   if(orig_value.at(0) == '\"' && orig_value.at(orig_value.size() - 1) == '\"')
   {
      return orig_value;
   }
   else if(is_unsigned_long_long(orig_value))
   {
      std::string trimmed_value = "";
      auto long_value = std::stoull(orig_value);
      for(unsigned int ind = 0; ind < GET_TYPE_SIZE(con); ind++)
      {
         trimmed_value = trimmed_value + (((1LLU << (GET_TYPE_SIZE(con) - ind - 1)) & long_value) ? '1' : '0');
      }
      return "\"" + trimmed_value + "\"";
   }
   else
   {
      return "std_logic_vector(to_unsigned(" + orig_value + ", " + STR(GET_TYPE_SIZE(con)) + "))";
   }
}

void VHDL_writer::write_library_declaration(const structural_objectRef& cir)
{
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   NP_functionalityRef NPF = GetPointer<module_o>(cir)->get_NP_functionality();
   if(!NPF or !NPF->exist_NP_functionality(NP_functionality::IP_LIBRARY))
   {
      indented_output_stream->Append("library IEEE;\n");
      indented_output_stream->Append("use IEEE.std_logic_1164.all;\n");
      indented_output_stream->Append("use IEEE.numeric_std.all;\n");
      indented_output_stream->Append("use IEEE.math_real.all;\n");
      indented_output_stream->Append("use STD.textio.all;\n");
      indented_output_stream->Append("use IEEE.std_logic_textio.all;\n");
      indented_output_stream->Append("-- synthesis translate_off\n");
      indented_output_stream->Append("use STD.env.all;\n");
      indented_output_stream->Append("-- synthesis translate_on\n");
      indented_output_stream->Append("use work.panda_pkg.all;\n");
      return;
   }
   std::string library = NPF->get_NP_functionality(NP_functionality::IP_LIBRARY);
   std::vector<std::string> library_list = string_to_container<std::vector<std::string>>(library, ";");
   for(const auto& l : library_list)
   {
      indented_output_stream->Append(l + ";\n");
   }
}

void VHDL_writer::write_module_declaration(const structural_objectRef& cir, bool)
{
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   indented_output_stream->Append("entity " + HDL_manager::get_mod_typename(cir) + " is \n");
   list_of_comp_already_def.clear();
}

void VHDL_writer::write_module_internal_declaration(const structural_objectRef& cir)
{
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   const auto mod_typename = HDL_manager::get_mod_typename(cir);
   indented_output_stream->Append("end " + mod_typename + ";\n\n");
   indented_output_stream->Append("architecture " + HDL_manager::convert_to_identifier(mod_typename + "_arch") +
                                  " of " + mod_typename + " is\n");
   indented_output_stream->Indent();
}

void VHDL_writer::write_port_declaration(const structural_objectRef& cir, bool last_port_to_analyze)
{
   THROW_ASSERT(cir->get_kind() == port_o_K || cir->get_kind() == port_vector_o_K,
                "Expected a port got something of different " + cir->get_id());
   port_o::port_direction dir;
   dir = GetPointer<port_o>(cir)->get_port_direction();
   indented_output_stream->Append(HDL_manager::convert_to_identifier(cir->get_id()) + " : ");
   switch(dir)
   {
      case port_o::IN:
      {
         indented_output_stream->Append("in");
         break;
      }
      case port_o::OUT:
      {
         indented_output_stream->Append("out");
         break;
      }
      case port_o::IO:
      {
         indented_output_stream->Append("inout");
         break;
      }
      case port_o::GEN:
      case port_o::UNKNOWN:
      default:
         THROW_ERROR("Something went wrong!");
   }
   indented_output_stream->Append(
       " " + (cir->get_kind() == port_o_K ? type_converter(cir->get_typeRef()) : "std_logic_vector") +
       type_converter_size(cir));
   if(not last_port_to_analyze)
   {
      indented_output_stream->Append(";");
   }
   indented_output_stream->Append("\n");
}

void VHDL_writer::write_component_declaration(const structural_objectRef& cir)
{
   auto* mod = GetPointer<module_o>(cir);
   THROW_ASSERT(mod, "Expected a module got a " + cir->get_kind_text() + ": " + cir->get_path());

   const auto mod_typename = HDL_manager::get_mod_typename(cir);

   if(!list_of_comp_already_def.insert(mod_typename).second)
   {
      return;
   }

   indented_output_stream->Append("\ncomponent " + mod_typename + "\n");
   write_module_parametrization_decl(cir);
   indented_output_stream->Append("port (\n");
   indented_output_stream->Indent();
   if(mod->get_in_port_size())
   {
      write_comment("IN\n");
      for(unsigned int i = 0; i < mod->get_in_port_size(); i++)
      {
         if(i == mod->get_in_port_size() - 1 && !mod->get_out_port_size() && !mod->get_in_out_port_size() &&
            !mod->get_gen_port_size())
         {
            write_port_declaration(mod->get_in_port(i), true);
         }
         else
         {
            write_port_declaration(mod->get_in_port(i), false);
         }
      }
   }
   if(mod->get_out_port_size())
   {
      write_comment("OUT\n");
      for(unsigned int i = 0; i < mod->get_out_port_size(); i++)
      {
         if(i == mod->get_out_port_size() - 1 && !mod->get_in_out_port_size() && !mod->get_gen_port_size())
         {
            write_port_declaration(mod->get_out_port(i), true);
         }
         else
         {
            write_port_declaration(mod->get_out_port(i), false);
         }
      }
   }
   if(mod->get_in_out_port_size())
   {
      write_comment("INOUT\n");
      for(unsigned int i = 0; i < mod->get_in_out_port_size(); i++)
      {
         if(i == mod->get_in_out_port_size() - 1 && !mod->get_gen_port_size())
         {
            write_port_declaration(mod->get_in_out_port(i), true);
         }
         else
         {
            write_port_declaration(mod->get_in_out_port(i), false);
         }
      }
   }
   if(mod->get_gen_port_size())
   {
      write_comment("Ports\n");
      for(unsigned int i = 0; i < mod->get_gen_port_size(); i++)
      {
         if(i == mod->get_gen_port_size() - 1)
         {
            write_port_declaration(mod->get_gen_port(i), true);
         }
         else
         {
            write_port_declaration(mod->get_gen_port(i), false);
         }
      }
   }
   indented_output_stream->Deindent();

   indented_output_stream->Append("\n);\nend component;\n");
}

void VHDL_writer::write_signal_declaration(const structural_objectRef& cir)
{
   if(cir->get_kind() == signal_o_K)
   {
      indented_output_stream->Append("signal " + HDL_manager::convert_to_identifier(cir->get_id()) + " : " +
                                     type_converter(cir->get_typeRef()) + type_converter_size(cir) + ";\n");
   }
   else if(cir->get_kind() == signal_vector_o_K and
           (cir->get_typeRef()->type == structural_type_descriptor::BOOL or
            cir->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL))
   {
      const structural_objectRef first_sig = GetPointer<signal_o>(cir)->get_signal(0);
      structural_type_descriptorRef Type_fs = first_sig->get_typeRef();
      auto n_sign = GetPointer<signal_o>(cir)->get_signals_size();
      auto size_fs = Type_fs->vector_size > 0 ? Type_fs->size * Type_fs->vector_size : Type_fs->size;
      auto lsb = GetPointer<signal_o>(cir)->get_lsb();
      auto msb = size_fs * n_sign + lsb;
      indented_output_stream->Append("signal " + HDL_manager::convert_to_identifier(cir->get_id()) +
                                     " : std_logic_vector (" + STR(msb - 1) + " downto " + STR(lsb) + ");\n");
   }
   else
   {
      THROW_UNREACHABLE("");
   }
}

void VHDL_writer::write_module_definition_begin(const structural_objectRef&)
{
   indented_output_stream->Deindent();
   indented_output_stream->Append("begin\n");
   indented_output_stream->Indent();
}

void VHDL_writer::write_module_instance_begin(const structural_objectRef& cir, const std::string& module_name,
                                              bool write_parametrization)
{
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   indented_output_stream->Append(HDL_manager::convert_to_identifier(cir->get_id()) + " : " + module_name);
   // check possible module parametrization
   if(write_parametrization)
   {
      write_module_parametrization(cir);
   }
   indented_output_stream->Append(" port map (");
   indented_output_stream->Indent();
}

void VHDL_writer::write_module_instance_end(const structural_objectRef&)
{
   indented_output_stream->Deindent();
   indented_output_stream->Append(");\n");
}

void VHDL_writer::write_module_definition_end(const structural_objectRef& cir, bool)
{
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   indented_output_stream->Deindent();
   indented_output_stream->Append(
       "\nend " + HDL_manager::convert_to_identifier(HDL_manager::get_mod_typename(cir) + "_arch") + ";\n\n");
}

/// Number of elements of a port vector in the generated VHDL. A vector without ports keeps one element, as in its
/// component declaration: the range of the port would be null otherwise.
static unsigned long long get_vhdl_ports_size(const structural_objectRef& port_vector)
{
   return std::max(1ULL, static_cast<unsigned long long>(GetPointer<port_o>(port_vector)->get_ports_size()));
}

/// String literal of size zero bits. It drives the unconnected inputs, which VHDL does not allow to leave open.
static std::string get_zero_literal(unsigned long long size)
{
   return "\"" + std::string(size, '0') + "\"";
}

void VHDL_writer::write_vector_port_binding(const structural_objectRef& port, bool first_port_analyzed)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Writing vector port binding of " + port->get_id());
   THROW_ASSERT(port, "NULL object_bounded received");
   THROW_ASSERT(port->get_kind() == port_vector_o_K, "Expected a port vector, got something of different");
   if(first_port_analyzed)
   {
      indented_output_stream->Append(",\n");
   }
   const structural_objectRef p_object_bounded = GetPointer<port_o>(port)->find_bounded_object(port->get_owner());
   if(p_object_bounded)
   {
      indented_output_stream->Append(HDL_manager::convert_to_identifier(port->get_id()));
      indented_output_stream->Append(" => ");
      if(p_object_bounded->get_kind() == port_vector_o_K)
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(p_object_bounded->get_id()));
      }
      else if(p_object_bounded->get_kind() == signal_vector_o_K)
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(p_object_bounded->get_id()));
      }
      else
      {
         THROW_UNREACHABLE("not expected case");
      }
   }
   else
   {
      const auto port_vector = GetPointer<port_o>(port);
      const auto vector_port_size = GET_TYPE_SIZE(port) * port_vector->get_ports_size();
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Vector port size is " + STR(vector_port_size));
      auto msb = vector_port_size - 1;
      bool open = true;
      for(unsigned int local_port_index = 0; local_port_index < port_vector->get_ports_size(); local_port_index++)
      {
         if(GetPointer<port_o>(port_vector->get_port(local_port_index))->find_bounded_object())
         {
            open = false;
         }
      }
      if(open)
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(port->get_id()));
         indented_output_stream->Append(" => " +
                                        (port_vector->get_port_direction() == port_o::IN ?
                                             get_zero_literal(GET_TYPE_SIZE(port) * get_vhdl_ports_size(port)) :
                                             "open"));
      }
      else
      {
         indented_output_stream->Indent();
         for(unsigned int local_port_index = 0; local_port_index < port_vector->get_ports_size(); local_port_index++)
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Considering port " + STR(local_port_index));
            if(local_port_index != 0)
            {
               indented_output_stream->Append(",\n");
            }
            indented_output_stream->Append(port->get_id());
            auto reverse_port_index = port_vector->get_ports_size() - local_port_index - 1;
            const auto object_bounded =
                GetPointer<port_o>(port_vector->get_port(reverse_port_index))->find_bounded_object();
            THROW_ASSERT(object_bounded, port_vector->get_port(reverse_port_index)->get_path());
            const auto single_port_size = GET_TYPE_SIZE(object_bounded);
            if(single_port_size == 1 and object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL)
            {
               indented_output_stream->Append("(" + STR(msb) + ")");
            }
            else
            {
               indented_output_stream->Append("(" + STR(msb) + " downto " + STR(msb - single_port_size + 1) + ")");
            }
            msb = msb - single_port_size;
            THROW_ASSERT(msb <= vector_port_size or msb + 1 == 0, STR(msb) + " of " + port->get_id());
            indented_output_stream->Append(" => ");
            if(object_bounded->get_kind() == port_o_K or object_bounded->get_kind() == port_vector_o_K or
               object_bounded->get_kind() == signal_o_K or object_bounded->get_kind() == signal_vector_o_K)
            {
               if(object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL or
                  object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
               {
                  indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_id()));
               }
               else
               {
                  indented_output_stream->Append("std_logic_vector(" +
                                                 HDL_manager::convert_to_identifier(object_bounded->get_id()) + ")");
               }
            }
            else if(object_bounded->get_kind() == constant_o_K)
            {
               std::string trimmed_value = getConstantStringValue(object_bounded);
               if(trimmed_value.at(0) == '\"' && single_port_size == 1 and
                  object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL)
               {
                  indented_output_stream->Append(std::string("'") + trimmed_value.at(1) + "'");
               }
               else
               {
                  indented_output_stream->Append(trimmed_value);
               }
            }
            else
            {
               THROW_UNREACHABLE("");
            }
         }
         indented_output_stream->Deindent();
      }
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Written vector port binding of " + port->get_id());
}

void VHDL_writer::write_port_binding(const structural_objectRef& port, const structural_objectRef& object_bounded,
                                     bool first_port_analyzed)
{
   THROW_ASSERT(port, "NULL object_bounded received");
   INDENT_DBG_MEX(
       DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
       "-->Write port binding " + port->get_id() + " (" + port->get_typeRef()->get_name() + ") => " +
           (object_bounded ? object_bounded->get_id() + " (" + object_bounded->get_typeRef()->get_name() + ")" : ""));
   THROW_ASSERT(port->get_kind() == port_o_K, "Expected a port got something of different");
   THROW_ASSERT(port->get_owner(), "The port has to have an owner");
   if(first_port_analyzed)
   {
      indented_output_stream->Append(",\n");
   }
   if(port->get_owner()->get_kind() == port_vector_o_K)
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Vector port");
      const auto port_name = HDL_manager::convert_to_identifier(port->get_owner()->get_id());
      if(object_bounded && object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL)
      {
         indented_output_stream->Append(port_name + "(" + STR(port->get_id()) + ") => ");
      }
      else
      {
         indented_output_stream->Append(port_name + "(" +
                                        STR(((std::stoull(port->get_id()) + 1) * GET_TYPE_SIZE(port)) - 1) +
                                        " downto " + STR(std::stoull(port->get_id()) * GET_TYPE_SIZE(port)) + ") => ");
      }
   }
   else if((port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL ||
            port->get_typeRef()->type == structural_type_descriptor::UINT) &&
           object_bounded && object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL)
   {
      indented_output_stream->Append(HDL_manager::convert_to_identifier(port->get_id()) + "(0) => ");
   }
   else
   {
      indented_output_stream->Append(HDL_manager::convert_to_identifier(port->get_id()) + " => ");
   }

   if(!object_bounded and GetPointer<port_o>(port)->get_port_direction() == port_o::IN)
   {
      if(port->get_typeRef()->type == structural_type_descriptor::BOOL)
      {
         indented_output_stream->Append("'0'");
      }
      else
      {
         indented_output_stream->Append(get_zero_literal(GET_TYPE_SIZE(port)));
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                     "<--Written port binding " + port->get_id() + " => " +
                         (object_bounded ? object_bounded->get_path() : ""));
      return;
   }
   THROW_ASSERT(object_bounded, "NULL object_bounded received");
   THROW_ASSERT(object_bounded->get_kind() != port_o_K || object_bounded->get_owner(),
                "A port has to have always an owner");
   if(object_bounded->get_kind() == constant_o_K)
   {
      std::string trimmed_value = getConstantStringValue(object_bounded);
      if(port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
      {
         indented_output_stream->Append(trimmed_value);
      }
      else if(port->get_typeRef()->type == structural_type_descriptor::BOOL)
      {
         if(port->get_owner()->get_kind() == port_vector_o_K)
         {
            indented_output_stream->Append(trimmed_value);
         }
         else if(trimmed_value.at(0) == '\"')
         {
            indented_output_stream->Append(std::string("'") + trimmed_value.at(1) + "'");
         }
         else
         {
            indented_output_stream->Append(trimmed_value);
         }
      }
      else if(port->get_typeRef()->type == structural_type_descriptor::UINT or
              port->get_typeRef()->type == structural_type_descriptor::INT or
              port->get_typeRef()->type == structural_type_descriptor::REAL or
              port->get_typeRef()->type == structural_type_descriptor::VECTOR_INT or
              port->get_typeRef()->type == structural_type_descriptor::VECTOR_UINT)
      {
         indented_output_stream->Append(trimmed_value);
      }
      else
      {
         THROW_UNREACHABLE(STR(port->get_typeRef()->get_name()));
      }
   }
   else if(port->get_typeRef()->type == object_bounded->get_typeRef()->type or
           object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL)
   {
      if(object_bounded->get_kind() == port_o_K && object_bounded->get_owner()->get_kind() == port_vector_o_K)
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_owner()->get_id()) +
                                        may_slice_string(object_bounded));
      }
      else
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_id()));
      }
   }
   else
   {
      if(port->get_typeRef()->type == structural_type_descriptor::BOOL and
         object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
         object_bounded->get_typeRef()->size == 1)
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_id()) + "(0)");
      }
      else if((port->get_typeRef()->type == structural_type_descriptor::INT and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL) or
              (port->get_typeRef()->type == structural_type_descriptor::INT and
               object_bounded->get_typeRef()->type == structural_type_descriptor::UINT) or
              (port->get_typeRef()->type == structural_type_descriptor::UINT and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL) or
              (port->get_typeRef()->type == structural_type_descriptor::REAL and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL) or
              (port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
               object_bounded->get_typeRef()->type == structural_type_descriptor::UINT) or
              (port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
               object_bounded->get_typeRef()->type == structural_type_descriptor::INT) or
              (port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
               object_bounded->get_typeRef()->type == structural_type_descriptor::REAL)
              /// This conversion is needed since vector of bool are mapped on VECTOR_UINT
              or (port->get_typeRef()->type == structural_type_descriptor::VECTOR_INT and
                  object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_UINT))
      {
         indented_output_stream->Append(type_converter(port->get_typeRef()) + "(" +
                                        (HDL_manager::convert_to_identifier(object_bounded->get_id())) + ")");
      }
      else if((port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_UINT) or
              (port->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_INT) or
              (port->get_typeRef()->type == structural_type_descriptor::VECTOR_INT and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL) or
              (port->get_typeRef()->type == structural_type_descriptor::VECTOR_UINT and
               object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL))
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_id()));
      }
      else if(port->get_typeRef()->type == structural_type_descriptor::BOOL and
              (object_bounded->get_typeRef()->type == structural_type_descriptor::UINT and
               object_bounded->get_typeRef()->size == 1))
      {
         indented_output_stream->Append(type_converter(port->get_typeRef()) + "(" +
                                        (HDL_manager::convert_to_identifier(object_bounded->get_id())) + "(0))");
      }
      else
      {
         THROW_UNREACHABLE("Conversion required on port binding: " + port->get_path() + "(" +
                           port->get_typeRef()->get_name() + ") (" + object_bounded->get_id() + "(" +
                           object_bounded->get_typeRef()->get_name() + ")");
      }
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "<--Written port binding " + port->get_id() + " => " +
                      (object_bounded ? object_bounded->get_id() : ""));
}

void VHDL_writer::write_io_signal_post_fix(const structural_objectRef& port, const structural_objectRef& sig)
{
   THROW_ASSERT(port && port->get_kind() == port_o_K, "Expected a port got something of different");
   THROW_ASSERT(port->get_owner(), "Expected a port with an owner");
   THROW_ASSERT(sig && (sig->get_kind() == signal_o_K || sig->get_kind() == constant_o_K),
                "Expected a signal or a constant, got something of different");
   std::string port_string;
   std::string signal_string;
   if(sig->get_kind() == constant_o_K)
   {
      signal_string = getConstantStringValue(sig);
   }
   else if(sig->get_kind() == signal_o_K)
   {
      if(sig->get_owner()->get_kind() == signal_vector_o_K)
      {
         const auto signal_slice = may_slice_string(sig);
         signal_string = HDL_manager::convert_to_identifier(sig->get_owner()->get_id()) + signal_slice;
      }
      else
      {
         signal_string = HDL_manager::convert_to_identifier(sig->get_id());
      }
   }
   if(port->get_owner()->get_kind() == port_vector_o_K)
   {
      port_string = HDL_manager::convert_to_identifier(port->get_owner()->get_id()) + may_slice_string(port);
   }
   else
   {
      port_string = HDL_manager::convert_to_identifier(port->get_id());
   }

   if(GetPointer<port_o>(port)->get_port_direction() == port_o::IN)
   {
      std::swap(port_string, signal_string);
   }

   if(port_string != signal_string)
   {
      const auto left = GetPointer<port_o>(port)->get_port_direction() == port_o::IN ? sig : port;
      const auto right = GetPointer<port_o>(port)->get_port_direction() == port_o::IN ? port : sig;
      if(left->get_typeRef()->type == structural_type_descriptor::UINT and
         right->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
      {
         signal_string = "unsigned(" + signal_string + ")";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::INT and
              right->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
      {
         signal_string = "signed(" + signal_string + ")";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
              right->get_typeRef()->type == structural_type_descriptor::UINT)
      {
         signal_string = "std_logic_vector(" + signal_string + ")";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::BOOL and
              (right->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL ||
               right->get_typeRef()->type == structural_type_descriptor::UINT ||
               right->get_typeRef()->type == structural_type_descriptor::INT))
      {
         signal_string = "" + signal_string + "(0)";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::BOOL and
              right->get_typeRef()->type == structural_type_descriptor::BOOL and right->get_kind() == constant_o_K)
      {
         if(signal_string.at(1) == '\"')
         {
            signal_string = std::string("'") + signal_string.at(1) + "'";
         }
      }
      indented_output_stream->Append(port_string + " <= " + signal_string + ";\n");
   }

   //   const auto left = GetPointer<port_o>(port)->get_port_direction() == port_o::IN ? sig : port;
   //   const auto right = GetPointer<port_o>(port)->get_port_direction() == port_o::IN ? port : sig;
   //   const auto left_string = HDL_manager::convert_to_identifier(left->get_id());
   //   const auto right_string = HDL_manager::convert_to_identifier(right->get_id());
   //   indented_output_stream->Append(left_string + " <= ");
   //   if(left->get_typeRef()->type == right->get_typeRef()->type)
   //   {
   //      indented_output_stream->Append(right_string + ";\n");
   //   }
   //   /// This part fix the assignment between std_logic_vector of size 1 and std_logic
   //   else if(left->get_typeRef()->type == structural_type_descriptor::BOOL and right->get_typeRef()->type ==
   //   structural_type_descriptor::VECTOR_BOOL)
   //   {
   //      THROW_ASSERT(sig->get_typeRef()->size == 1, "Unexpected pattern");
   //      indented_output_stream->Append(right_string + "(0);\n");
   //   }
   //   else if(left->get_owner() and left->get_owner()->get_kind() == port_vector_o_K)
   //   {
   //      indented_output_stream->Append(right_string + "(" + left->get_id() + ");\n");
   //   }
   //   else if(left->get_typeRef()->type == structural_type_descriptor::INT and right->get_typeRef()->type ==
   //   structural_type_descriptor::VECTOR_BOOL)
   //   {
   //      indented_output_stream->Append("signed(" + right_string + ");\n");
   //   }
   //   else if(left->get_typeRef()->type == structural_type_descriptor::UINT and right->get_typeRef()->type ==
   //   structural_type_descriptor::VECTOR_BOOL)
   //   {
   //      indented_output_stream->Append("unsigned(" + right_string + ");\n");
   //   }
   //   else if(left->get_typeRef()->type == structural_type_descriptor::REAL and right->get_typeRef()->type ==
   //   structural_type_descriptor::VECTOR_BOOL)
   //   {
   //      indented_output_stream->Append(right_string + ";\n");
   //   }
   //   else if(left->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and right->get_typeRef()->type ==
   //   structural_type_descriptor::UINT)
   //   {
   //      indented_output_stream->Append("std_logic_vector(" + right_string + ");\n");
   //   }
   //   else
   //   {
   //      THROW_UNREACHABLE(left_string + "(" + left->get_typeRef()->get_name() + ") <= " + right_string + "(" +
   //      right->get_typeRef()->get_name() + ")");
   //   }
}

void VHDL_writer::write_io_signal_post_fix_vector(const structural_objectRef& port, const structural_objectRef& sig)
{
   THROW_ASSERT(port && port->get_kind() == port_vector_o_K, "Expected a port got something of different");
   THROW_ASSERT(port->get_owner(), "Expected a port with an owner");
   THROW_ASSERT(sig && sig->get_kind() == signal_vector_o_K, "Expected a signal got something of different");
   std::string port_string;
   std::string signal_string;
   signal_string = HDL_manager::convert_to_identifier(sig->get_id());
   port_string = HDL_manager::convert_to_identifier(port->get_id());

   if(GetPointer<port_o>(port)->get_port_direction() == port_o::IN)
   {
      std::swap(port_string, signal_string);
   }

   if(port_string != signal_string)
   {
      const auto left = GetPointer<port_o>(port)->get_port_direction() == port_o::IN ? sig : port;
      const auto right = GetPointer<port_o>(port)->get_port_direction() == port_o::IN ? port : sig;
      if(left->get_typeRef()->type == structural_type_descriptor::UINT and
         right->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
      {
         signal_string = "unsigned(" + signal_string + ")";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::INT and
              right->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
      {
         signal_string = "signed(" + signal_string + ")";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL and
              right->get_typeRef()->type == structural_type_descriptor::UINT)
      {
         signal_string = "std_logic_vector(" + signal_string + ")";
      }
      else if(left->get_typeRef()->type == structural_type_descriptor::BOOL and
              right->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL)
      {
         signal_string = "" + signal_string + "(0)";
      }
      indented_output_stream->Append(port_string + " <= " + signal_string + ";\n");
   }
}

void VHDL_writer::write_module_parametrization(const structural_objectRef& cir)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Writing module generics of " + cir->get_path());
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   auto* mod = GetPointer<module_o>(cir);
   /// writing memory-related parameters

   bool first_it = true;
   if(mod->ExistsParameter(MEMORY_PARAMETER))
   {
      std::string memory_str = mod->GetParameter(MEMORY_PARAMETER);
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Memory parameters are " + memory_str);
      std::vector<std::string> mem_tag = string_to_container<std::vector<std::string>>(memory_str, ";");
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Found " + STR(mem_tag.size()) + " parameters");
      for(const auto& i : mem_tag)
      {
         std::vector<std::string> mem_add = string_to_container<std::vector<std::string>>(i, "=");
         THROW_ASSERT(mem_add.size() == 2, "malformed address");
         if(first_it)
         {
            indented_output_stream->Append(" generic map(");
            indented_output_stream->Indent();
            first_it = false;
         }
         else
         {
            indented_output_stream->Append(",\n");
         }
         std::string name = mem_add[0];
         std::string value;
         if(mod->get_owner() && GetPointer<module_o>(mod->get_owner()) &&
            GetPointer<module_o>(mod->get_owner())->ExistsParameter(MEMORY_PARAMETER))
         {
            value = name;
         }
         else
         {
            value = mem_add[1];
         }
         indented_output_stream->Append(name + "=>(" + value + ")");
      }
   }

   const NP_functionalityRef& np = mod->get_NP_functionality();
   if(np)
   {
      std::vector<std::pair<std::string, structural_objectRef>> library_parameters;
      mod->get_NP_library_parameters(cir, library_parameters);

      for(const auto& library_parameter : library_parameters)
      {
         if(first_it)
         {
            indented_output_stream->Append(" generic map(");
            indented_output_stream->Indent();
            first_it = false;
         }
         else
         {
            indented_output_stream->Append(",\n");
         }
         const std::string& name = library_parameter.first;
         structural_objectRef obj = library_parameter.second;
         if(obj)
         {
            structural_type_descriptor::s_type type = obj->get_typeRef()->type;
            if((type == structural_type_descriptor::VECTOR_INT || type == structural_type_descriptor::VECTOR_UINT ||
                type == structural_type_descriptor::VECTOR_REAL))
            {
               indented_output_stream->Append(HDL_manager::convert_to_identifier(BITSIZE_PREFIX + name) + "=>" +
                                              STR(obj->get_typeRef()->size));
               indented_output_stream->Append("," + HDL_manager::convert_to_identifier(NUM_ELEM_PREFIX + name) + "=>" +
                                              STR(obj->get_typeRef()->vector_size));
            }
            else
            {
               indented_output_stream->Append(HDL_manager::convert_to_identifier(BITSIZE_PREFIX + name) + "=>" +
                                              STR(GET_TYPE_SIZE(obj)));
               if(obj->get_kind() == port_vector_o_K)
               {
                  indented_output_stream->Append(", " + HDL_manager::convert_to_identifier(PORTSIZE_PREFIX + name) +
                                                 "=>" + STR(get_vhdl_ports_size(obj)));
               }
            }
         }
         else
         {
            const auto parameter = mod->GetParameter(name);
            const auto parameter_type = mod->get_parameter_type(TM, name);
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Parameter " + name + " has value " + parameter);
            switch(parameter_type)
            {
               case(structural_type_descriptor::OTHER):
               {
                  if(parameter.substr(0, 2) == "\"\"")
                  {
                     indented_output_stream->Append(name + "=>" + parameter.substr(1, parameter.size() - 2));
                  }
                  else
                  {
                     THROW_UNREACHABLE("");
                  }
                  break;
               }
               case structural_type_descriptor::VECTOR_BOOL:
               {
                  if(parameter.front() == '\"' and parameter.back() == '\"')
                  {
                     indented_output_stream->Append(name + "=>" + parameter);
                  }
                  /// Generic of owner module
                  else if(mod->get_owner())
                  {
                     if(GetPointer<const module_o>(mod->get_owner()))
                     {
                        if(mod->get_owner()->ExistsParameter(parameter))
                        {
#if HAVE_ASSERTS
                           const auto actual_parameter_type =
                               GetPointer<const module_o>(mod->get_owner())->get_parameter_type(TM, parameter);
#endif
                           THROW_ASSERT(actual_parameter_type == parameter_type, "");
                        }
                        else if(mod->get_owner()->ExistsParameter(MEMORY_PARAMETER))
                        {
#if HAVE_ASSERTS
                           bool found = false;
#endif
                           std::string memory_str = mod->get_owner()->GetParameter(MEMORY_PARAMETER);
                           std::vector<std::string> mem_tag =
                               string_to_container<std::vector<std::string>>(memory_str, ";");
                           for(const auto& i : mem_tag)
                           {
                              std::vector<std::string> mem_add = string_to_container<std::vector<std::string>>(i, "=");
                              THROW_ASSERT(mem_add.size() == 2, "malformed address");
                              INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                             "---Checking owner memory parameter " + mem_add[0]);
                              if(mem_add[0] == parameter)
                              {
                                 /// If we reach this point actual parameter of current module is formal parameter of
                                 /// owner module of type memory Since memory parameters are integer and parameter of
                                 /// current module is std_logic_vector conversion has to be added We need to know the
                                 /// size of the generic (name), but this is not possible examining only the current
                                 /// generic At the moment his pattern has been encountered only in constant_value, so
                                 /// we use information about another generic that we know exist int that module
                                 THROW_ASSERT(mod->get_typeRef()->id_type == "constant_value",
                                              mod->get_typeRef()->id_type);
                                 THROW_ASSERT(mod->get_out_port_size() == 1, STR(mod->get_out_port_size()));
                                 indented_output_stream->Append(
                                     name + "=> std_logic_vector(to_unsigned(" + parameter + ", " +
                                     STR(STD_GET_SIZE(mod->get_out_port(0)->get_typeRef())) + "))");
#if HAVE_ASSERTS
                                 found = true;
#endif
                                 break;
                              }
                           }
                           THROW_ASSERT(found, parameter + " " + memory_str);
                           break;
                        }
                        else
                        {
                           THROW_UNREACHABLE("");
                        }
                     }
                     else
                     {
                        THROW_UNREACHABLE("");
                     }
                  }
                  else
                  {
                     THROW_UNREACHABLE("");
                  }
                  break;
               }
               case structural_type_descriptor::INT:
               case structural_type_descriptor::REAL:
               {
                  if(parameter.front() == '\"' and parameter.back() == '\"')
                  {
                     long long int value = 0;
                     long long int mult = 1;
                     for(const auto digit : boost::adaptors::reverse(parameter.substr(1, parameter.size() - 2)))
                     {
                        if(digit == '1')
                        {
                           value += mult;
                        }
                        else if(digit == '0')
                        {
                        }
                        else
                        {
                           THROW_UNREACHABLE(parameter);
                        }
                        mult *= 2;
                     }
                     indented_output_stream->Append(name + "=>" + STR(value));
                  }
                  else
                  {
                     indented_output_stream->Append(name + "=>" + parameter);
                  }
                  break;
               }
               case structural_type_descriptor::BOOL:
               case structural_type_descriptor::UINT:
               case structural_type_descriptor::USER:
               case structural_type_descriptor::VECTOR_INT:
               case structural_type_descriptor::VECTOR_UINT:
               case structural_type_descriptor::VECTOR_REAL:
               case structural_type_descriptor::VECTOR_USER:
               case structural_type_descriptor::UNKNOWN:
               {
                  THROW_UNREACHABLE("Type of parameter " + parameter + " (" + STR(parameter_type) + ") not supported");
                  break;
               }
               default:
                  THROW_UNREACHABLE("");
            }
         }
      }
   }
   if(!first_it)
   {
      indented_output_stream->Deindent();
      indented_output_stream->Append(")");
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Written module generics of " + cir->get_path());
}

void VHDL_writer::write_state_declaration(const structural_objectRef&, const std::list<std::string>& list_of_states,
                                          const std::string&, const std::string& reset_state, bool one_hot)
{
   auto it_end = list_of_states.end();
   size_t n_states = list_of_states.size();
   auto bitsnumber = language_writer::bitnumber(static_cast<unsigned int>(n_states - 1));
   /// adjust in case states are not consecutive
   unsigned max_value = 0;
   for(auto it = list_of_states.begin(); it != it_end; ++it)
   {
      max_value = std::max(max_value, static_cast<unsigned>(std::stoul(it->substr(strlen(FSMInfo::stateNamePrefix)))));
   }
   if(max_value != n_states - 1)
   {
      bitsnumber = language_writer::bitnumber(max_value);
   }

   write_comment("define the states of FSM model\n");
   if(one_hot or ((parameters->isOption(OPT_generate_vcd) and parameters->getOption<bool>(OPT_generate_vcd)) or
                  (parameters->isOption(OPT_discrepancy) and parameters->getOption<bool>(OPT_discrepancy))))
   {
      for(const auto& state : list_of_states)
      {
         if(one_hot)
         {
            indented_output_stream->Append(
                "constant " + state + ": std_logic_vector(" + STR(max_value) + " downto 0) := \"" +
                encode_one_hot(1 + max_value,
                               static_cast<unsigned>(std::stoul(state.substr(strlen(FSMInfo::stateNamePrefix))))) +
                "\";\n");
         }
         else
         {
            indented_output_stream->Append(
                "constant " + state + ": std_logic_vector(" + STR(bitsnumber - 1) + " downto 0) := \"" +
                NumberToBinaryString(std::stoul(state.substr(strlen(FSMInfo::stateNamePrefix))), bitsnumber) + "\";\n");
         }
      }
      if(one_hot)
      {
         indented_output_stream->Append("signal present_state : std_logic_vector(" + STR(max_value) +
                                        " downto 0) := " + reset_state + ";\n");
         indented_output_stream->Append("signal next_state : std_logic_vector(" + STR(max_value) + " downto 0);\n");
      }
      else
      {
         indented_output_stream->Append("signal present_state : std_logic_vector(" + STR(bitsnumber - 1) +
                                        " downto 0) := " + reset_state + ";\n");
         indented_output_stream->Append("signal next_state : std_logic_vector(" + STR(bitsnumber - 1) +
                                        " downto 0);\n");
      }
   }
   else
   {
      indented_output_stream->Append("type state_type is (");
      unsigned int count = 0;
      for(auto it = list_of_states.begin(); it != it_end; ++it)
      {
         indented_output_stream->Append(*it);
         count++;
         if(count != n_states)
         {
            indented_output_stream->Append(", ");
         }
      }
      indented_output_stream->Append(");\n");
      indented_output_stream->Append("signal present_state, next_state : state_type;\n");
   }
}

void VHDL_writer::write_stage_declaration(const structural_objectRef&, int nStages)
{
   indented_output_stream->Append("signal present_stages : std_logic_vector(" + STR(nStages - 1) + " downto 0);\n");
   indented_output_stream->Append("signal next_stages : std_logic_vector(" + STR(nStages - 1) + " downto 0);\n");
   indented_output_stream->Append("signal current_stages : std_logic_vector(" + STR(nStages - 1) + " downto 0);\n");
}

void VHDL_writer::write_present_state_update(const structural_objectRef, const std::string& reset_state,
                                             const std::string& reset_port, const std::string& clock_port,
                                             const std::string& reset_type, bool)
{
   write_comment("concurrent process#1: state register\n");
   if(reset_type == "no" || reset_type == "sync")
   {
      indented_output_stream->Append("state_reg: process(" + clock_port + ")\n");
      indented_output_stream->Append("begin\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("if(" + clock_port + "'event and " + clock_port + "='1') then\n");
      indented_output_stream->Indent();
      if(!parameters->getOption<bool>(OPT_reset_level))
      {
         indented_output_stream->Append("if(" + reset_port + "='0') then\n");
      }
      else
      {
         indented_output_stream->Append("if(" + reset_port + "='1') then\n");
      }
      indented_output_stream->Indent();
      indented_output_stream->Append("present_state <= " + reset_state + ";\n");
      indented_output_stream->Deindent();
      indented_output_stream->Append("else\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("present_state <= next_state;\n");
      indented_output_stream->Deindent();
      indented_output_stream->Append("end if;\n");
   }
   else
   {
      indented_output_stream->Append("state_reg: process(" + clock_port + ", " + reset_port + ")\n");
      indented_output_stream->Append("begin\n");
      indented_output_stream->Indent();
      if(!parameters->getOption<bool>(OPT_reset_level))
      {
         indented_output_stream->Append("if(" + reset_port + "='0') then\n");
      }
      else
      {
         indented_output_stream->Append("if(" + reset_port + "='1') then\n");
      }
      indented_output_stream->Indent();
      indented_output_stream->Append("present_state <= " + reset_state + ";\n");
      indented_output_stream->Deindent();
      indented_output_stream->Append("elsif(" + clock_port + "'event and " + clock_port + "='1') then\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("present_state <= next_state;\n");
   }
   indented_output_stream->Deindent();
   indented_output_stream->Append("end if;\n");
   indented_output_stream->Deindent();
   indented_output_stream->Append("end process;\n");
}

void VHDL_writer::write_present_stages_update(const structural_objectRef, const std::string& reset_port,
                                              const std::string& clock_port, const std::string& reset_type,
                                              const std::string& start_port, int nStages)
{
   write_comment("concurrent process#1: stages register\n");
   if(reset_type == "no" || reset_type == "sync")
   {
      indented_output_stream->Append("stage_reg: process(" + clock_port + ")\n");
      indented_output_stream->Append("begin\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("if(" + clock_port + "'event and " + clock_port + "='1') then\n");
      indented_output_stream->Indent();
      if(!parameters->getOption<bool>(OPT_reset_level))
      {
         indented_output_stream->Append("if(" + reset_port + "='0') then\n");
      }
      else
      {
         indented_output_stream->Append("if(" + reset_port + "='1') then\n");
      }
      indented_output_stream->Indent();
      indented_output_stream->Append("present_stages <= (others => '0');\n");
      indented_output_stream->Deindent();
      indented_output_stream->Append("else\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("present_stages <= next_stages;\n");
      indented_output_stream->Deindent();
      indented_output_stream->Append("end if;\n");
   }
   else
   {
      indented_output_stream->Append("state_reg: process(" + clock_port + ", " + reset_port + ")\n");
      indented_output_stream->Append("begin\n");
      indented_output_stream->Indent();
      if(!parameters->getOption<bool>(OPT_reset_level))
      {
         indented_output_stream->Append("if(" + reset_port + "='0') then\n");
      }
      else
      {
         indented_output_stream->Append("if(" + reset_port + "='1') then\n");
      }
      indented_output_stream->Indent();
      indented_output_stream->Append("present_stages <= (others => '0');\n");
      indented_output_stream->Deindent();
      indented_output_stream->Append("elsif(" + clock_port + "'event and " + clock_port + "='1') then\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("present_stages <= next_stages;\n");
   }
   indented_output_stream->Deindent();
   indented_output_stream->Append("end if;\n");
   indented_output_stream->Deindent();
   indented_output_stream->Append("end process;\n");
   indented_output_stream->Append("current_stages <= present_stages or (std_logic_vector(to_unsigned(0, " +
                                  std::to_string(nStages - 1) + ")) & " + start_port + ");\n");
}

void VHDL_writer::write_transition_output_functions(
    bool single_proc, unsigned int output_index, const structural_objectRef& cir, const std::string& reset_state,
    const std::string& reset_port, const std::string& start_port, const std::string& clock_port,
    std::vector<std::string>::const_iterator& first, std::vector<std::string>::const_iterator& end, bool,
    const std::map<unsigned int, std::map<std::string, std::set<unsigned int>>>& bypass_signals,
    const std::string& fsm_stage_i)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Writing transition output function");
   auto* mod = GetPointer<module_o>(cir);
   boost::char_separator<char> state_sep(":", nullptr);
   boost::char_separator<char> sep(" ", nullptr);
   using tokenizer = boost::tokenizer<boost::char_separator<char>>;

   /// a pipelined function that a caller can stall has a stall input: it is not a transition condition
   const auto has_stall_port = mod->find_member(STALL_PORT_NAME, port_o_K, cir) != nullptr;
   const unsigned int numInputIgnored = has_stall_port ? 4U : 3U;
   /// initialization of the stage data structures
   std::set<std::string> dummy_states;
   std::map<std::string, std::map<int, int>> stages_relations_out;
   std::map<std::string, std::map<int, int>> stages_relations_in;
   /// output driving the stall inputs of the stallable units (-1 when there is none)
   int stall_selector_output = -1;
   /// outputs that a stall forces to zero
   std::set<unsigned int> stall_gated_outputs;
   int nStages = 0;
   if(fsm_stage_i.size())
   {
      const auto StageVec = string_to_container<std::vector<std::string>>(fsm_stage_i, "|", false);
      THROW_ASSERT(StageVec.size() == 4 || StageVec.size() == 6, "unexpected stage format");
      THROW_ASSERT((StageVec.size() == 6) == has_stall_port, "stall fields and stall input do not match");
      nStages = std::stoi(StageVec.at(0));
      THROW_ASSERT(nStages > 1, "at least two stages are needed in a pipelined function");
      const auto DS = string_to_container<std::vector<std::string>>(StageVec.at(1), ";", false);
      for(const auto& ds : DS)
      {
         dummy_states.insert(ds);
      }
      const auto StagesOut = string_to_container<std::vector<std::string>>(StageVec.at(2), ";", true);
      for(const auto& st_tuple : StagesOut)
      {
         const auto tuple = string_to_container<std::vector<std::string>>(st_tuple, ":", true);
         THROW_ASSERT(tuple.size() == 3, "unexpected stage format");
         auto cmd_stage = std::stoi(tuple.at(2)) - 1;
         THROW_ASSERT(cmd_stage >= 0, "Unexpected stage value");
         stages_relations_out[tuple.at(0)][std::stoi(tuple.at(1))] = cmd_stage;
      }
      const auto StagesIn = string_to_container<std::vector<std::string>>(StageVec.at(3), ";", true);
      for(const auto& st_tuple : StagesIn)
      {
         const auto tuple = string_to_container<std::vector<std::string>>(st_tuple, ":", true);
         THROW_ASSERT(tuple.size() == 3, "unexpected stage format");
         auto cmd_stage = std::stoi(tuple.at(2));
         THROW_ASSERT(cmd_stage >= 0, "Unexpected stage value");
         stages_relations_in[tuple.at(0)][std::stoi(tuple.at(1))] = cmd_stage;
      }
      if(StageVec.size() == 6)
      {
         if(!StageVec.at(4).empty())
         {
            stall_selector_output = std::stoi(StageVec.at(4));
         }
         for(const auto& gated : string_to_container<std::vector<std::string>>(StageVec.at(5), ";", true))
         {
            stall_gated_outputs.insert(static_cast<unsigned int>(std::stoul(gated)));
         }
      }
   }
   THROW_ASSERT(!has_stall_port || single_proc, "a stall input requires a single-process FSM");

   /// get the default output of the reset state

   write_comment("concurrent process#" + STR(output_index) + ": combinational logic\n");
   indented_output_stream->Append("comb_logic" + STR(output_index) + ": process(present_state");
   for(unsigned int i = 0; i < mod->get_in_port_size(); i++)
   {
      std::string port_name = HDL_manager::convert_to_identifier(mod->get_in_port(i)->get_id());
      if(port_name != clock_port and port_name != reset_port && (fsm_stage_i.size() == 0 || port_name != start_port))
      {
         indented_output_stream->Append(", " + port_name);
      }
   }
   if(fsm_stage_i.size())
   {
      indented_output_stream->Append(", current_stages");
      if(has_stall_port)
      {
         indented_output_stream->Append(", present_stages");
      }
   }
   indented_output_stream->Append(")\n");

   indented_output_stream->Append("begin\n");
   indented_output_stream->Indent();

   /// set the defaults
   std::vector<std::string> default_output;
   for(unsigned int i = 0; i < mod->get_out_port_size(); i++)
   {
      if(mod->get_out_port(i)->get_id() == PRESENT_STATE_PORT_NAME)
      {
         continue;
      }
      if(mod->get_out_port(i)->get_id() == NEXT_STATE_PORT_NAME)
      {
         continue;
      }
      const auto is_idle_port = mod->get_out_port(i)->get_id() == IDLE_PORT_NAME;
      default_output.emplace_back(is_idle_port ? "1" : "0");
      if(!single_proc && output_index != i)
      {
         continue;
      }
      std::string port_name = HDL_manager::convert_to_identifier(mod->get_out_port(i)->get_id());
      indented_output_stream->Append(port_name + (is_idle_port ? " <= '1';\n" : " <= '0';\n"));
   }
   if(single_proc || output_index == mod->get_out_port_size())
   {
      indented_output_stream->Append("next_state <= " + reset_state + ";\n");
   }
   if(fsm_stage_i.size())
   {
      indented_output_stream->Append("next_stages <= current_stages;\n");
   }

   indented_output_stream->Append("case present_state is\n");
   indented_output_stream->Indent();

   for(auto first_it = first; first_it != end; ++first_it)
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Writing " + *first_it);
      tokenizer state_tokens_first(*first_it, state_sep);

      tokenizer::const_iterator its = state_tokens_first.begin();

      std::string state_description = *its;
      ++its;

      std::vector<std::string> state_transitions;
      for(; its != state_tokens_first.end(); ++its)
      {
         state_transitions.push_back(*its);
      }

      tokenizer tokens_curr(state_description, sep);
      /// get the present state
      its = tokens_curr.begin();
      std::string present_state = HDL_manager::convert_to_identifier(*its);
      /// get the current output
      ++its;
      const auto current_output = string_to_container<std::vector<std::string>>(*its, "/");

      /// check if we can skip this state or transitions
      bool skip_state = !single_proc && output_index != mod->get_out_port_size() &&
                        default_output[output_index] == current_output[output_index];
      bool skip_state_transition = !single_proc && output_index != mod->get_out_port_size();
      if(!single_proc && output_index != mod->get_out_port_size())
      {
         for(const auto& current_transition : state_transitions)
         {
            tokenizer transition_tokens(current_transition, sep);
            tokenizer::const_iterator itt = transition_tokens.begin();

            // std::string current_input;
            tokenizer::const_iterator current_input_it;
            std::string input_string = *itt;
            if(mod->get_in_port_size() - numInputIgnored) // clock, reset and start are always present
            {
               boost::char_separator<char> comma_sep(",", nullptr);
               tokenizer current_input_tokens(input_string, comma_sep);
               current_input_it = current_input_tokens.begin();
               ++itt;
            }
            ++itt;
            const auto transition_outputs = string_to_container<std::vector<std::string>>(*itt, "/");
            ++itt;
            THROW_ASSERT(itt == transition_tokens.end(), "Bad transition format");
            if(transition_outputs[output_index] != "-")
            {
               skip_state = false;
               skip_state_transition = false;
            }
         }
      }
      if(skip_state)
      {
         continue;
      }

      indented_output_stream->Append("when " + present_state + " =>\n");
      indented_output_stream->Indent();

      if(reset_state == present_state)
      {
         if(fsm_stage_i.size())
         {
            indented_output_stream->Append("if(current_stages = std_logic_vector(to_unsigned(0, " +
                                           std::to_string(nStages) + "))) then\n");
         }
         else
         {
            indented_output_stream->Append("if(" + start_port + " /= '1') then\n");
         }
         for(unsigned int i = 0; i < mod->get_out_port_size(); i++)
         {
            if(mod->get_out_port(i)->get_id() == PRESENT_STATE_PORT_NAME)
            {
               continue;
            }
            if(mod->get_out_port(i)->get_id() == NEXT_STATE_PORT_NAME)
            {
               continue;
            }
            if(starts_with(mod->get_out_port(i)->get_id(), "selector_MUX") ||
               starts_with(mod->get_out_port(i)->get_id(), "wrenable_reg"))
            {
               auto port_name = HDL_manager::convert_to_identifier(mod->get_out_port(i)->get_id());
               if((single_proc || output_index == i) &&
                  (parameters->IsParameter("enable-FSMX") && parameters->GetParameter<int>("enable-FSMX") == 1))
               {
                  indented_output_stream->Append("  " + port_name + " <= 'X';\n");
               }
            }
         }
         if(single_proc || output_index == mod->get_out_port_size())
         {
            indented_output_stream->Append("  next_state <= " + present_state + ";\n");
         }
         indented_output_stream->Append("else\n");
         indented_output_stream->Indent();
      }

      bool unique_transition = (state_transitions.size() == 1);
      if(current_output != default_output && (single_proc || !unique_transition || skip_state_transition))
      {
         for(unsigned int i = 0; i < mod->get_out_port_size(); i++)
         {
            if(mod->get_out_port(i)->get_id() == PRESENT_STATE_PORT_NAME)
            {
               continue;
            }
            if(mod->get_out_port(i)->get_id() == NEXT_STATE_PORT_NAME)
            {
               continue;
            }
            std::string port_name = HDL_manager::convert_to_identifier(mod->get_out_port(i)->get_id());
            if(default_output[i] != current_output[i])
            {
               if(single_proc || output_index == i)
               {
                  if(current_output[i] == "1")
                  {
                     if(bypass_signals.find(i) == bypass_signals.end() ||
                        bypass_signals.find(i)->second.find(present_state) == bypass_signals.find(i)->second.end())
                     {
                        if(stages_relations_out.count(present_state) &&
                           stages_relations_out.at(present_state).count(static_cast<int>(i)))
                        {
                           indented_output_stream->Append(
                               port_name + " <= current_stages(" +
                               std::to_string(stages_relations_out.at(present_state).at(static_cast<int>(i))) + ");\n");
                        }
                        else
                        {
                           indented_output_stream->Append(port_name + " <= '1';\n");
                        }
                     }
                     else
                     {
                        indented_output_stream->Append(port_name + " <= ");
                        for(const auto& stateIns : bypass_signals.find(i)->second)
                        {
                           if(stateIns.first != present_state)
                           {
                              continue;
                           }
                           bool first_i = true;
                           for(const auto& in : stateIns.second)
                           {
                              if(first_i)
                              {
                                 first_i = false;
                              }
                              else
                              {
                                 indented_output_stream->Append(" or ");
                              }
                              auto in_port_name = HDL_manager::convert_to_identifier(mod->get_in_port(in)->get_id());
                              indented_output_stream->Append(in_port_name);
                           }
                        }
                        indented_output_stream->Append(";\n");
                     }
                  }
                  else if(current_output[i] == "0")
                  {
                     indented_output_stream->Append(port_name + " <= '0';\n");
                  }
                  else if(current_output[i] == "2")
                  {
                     indented_output_stream->Append(port_name + " <= 'X';\n");
                  }
                  else
                  {
                     THROW_ERROR("Unsupported value in current output");
                  }
               }
            }
         }
      }

      if(!skip_state_transition)
      {
         for(unsigned int i = 0; i < state_transitions.size(); i++)
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Writing transition " + state_transitions[i]);
            // std::cerr << " transition '" << state_transitions[i] << "'" << std::endl;
            tokenizer transition_tokens(state_transitions[i], sep);
            tokenizer::const_iterator itt = transition_tokens.begin();
            THROW_ASSERT(itt != transition_tokens.end(), "");

            // std::string current_input;
            tokenizer::const_iterator current_input_it;
            std::string input_string = *itt;
            if(mod->get_in_port_size() - numInputIgnored) // clock, reset and start are always present
            {
               boost::char_separator<char> comma_sep(",", nullptr);
               tokenizer current_input_tokens(input_string, comma_sep);
               current_input_it = current_input_tokens.begin();
               ++itt;
            }
            THROW_ASSERT(itt != transition_tokens.end(), "");
            std::string next_state = HDL_manager::convert_to_identifier(*itt);
            ++itt;
            THROW_ASSERT(itt != transition_tokens.end(), "");
            const auto transition_outputs = string_to_container<std::vector<std::string>>(*itt, "/");
            ++itt;
            THROW_ASSERT(itt == transition_tokens.end(), "Bad transition format");

            if(!unique_transition)
            {
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Not single transition");
               if(i == 0)
               {
                  indented_output_stream->Append("if(");
               }
               else if((i + 1) == state_transitions.size())
               {
                  indented_output_stream->Append("else\n");
               }
               else
               {
                  indented_output_stream->Append("elsif(");
               }
               if((i + 1) < state_transitions.size())
               {
                  bool first_test = true;
                  for(unsigned int ind = 0; ind < mod->get_in_port_size(); ind++)
                  {
                     std::string port_name = HDL_manager::convert_to_identifier(mod->get_in_port(ind)->get_id());
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Considering port " + port_name);
                     auto port_size = mod->get_in_port(ind)->get_typeRef()->size;
                     auto vec_size = mod->get_in_port(ind)->get_typeRef()->vector_size;
                     if(port_name != reset_port && port_name != clock_port && port_name != start_port &&
                        port_name != STALL_PORT_NAME)
                     {
                        std::string in_or_conditions = *current_input_it;
                        boost::char_separator<char> pipe_sep("|", nullptr);
                        tokenizer in_or_conditions_tokens(in_or_conditions, pipe_sep);
                        THROW_ASSERT(in_or_conditions_tokens.begin() != in_or_conditions_tokens.end(), "");

                        if((*in_or_conditions_tokens.begin()) != "-")
                        {
                           if(!first_test)
                           {
                              indented_output_stream->Append(" and ");
                           }
                           else
                           {
                              first_test = false;
                           }
                           bool first_test_or = true;
                           bool need_parenthesis = false;
                           std::string res_or_conditions;
                           for(tokenizer::const_iterator in_or_conditions_tokens_it = in_or_conditions_tokens.begin();
                               in_or_conditions_tokens_it != in_or_conditions_tokens.end();
                               ++in_or_conditions_tokens_it)
                           {
                              THROW_ASSERT((*in_or_conditions_tokens_it) != "-", "wrong conditions structure");
                              if(!first_test_or)
                              {
                                 res_or_conditions += " or ";
                                 need_parenthesis = true;
                              }
                              else
                              {
                                 first_test_or = false;
                              }

                              /// the operation runs only when its stage holds a call: otherwise it never ends
                              const auto has_stage = stages_relations_in.count(present_state) &&
                                                     stages_relations_in.at(present_state).count(static_cast<int>(ind));
                              if(has_stage)
                              {
                                 res_or_conditions +=
                                     "(current_stages(" +
                                     std::to_string(stages_relations_in.at(present_state).at(static_cast<int>(ind))) +
                                     ") = '1' and ";
                              }
                              res_or_conditions += port_name;
                              if((*in_or_conditions_tokens_it)[0] == '&')
                              {
                                 auto pos = std::stoull((*in_or_conditions_tokens_it).substr(1));
                                 res_or_conditions += std::string("(") + STR(pos) + ") = '1'";
                              }
                              else
                              {
                                 res_or_conditions +=
                                     std::string(" = ") + ((*in_or_conditions_tokens_it)[0] == '-' ? "-" : "");
                                 if(port_size > 1 || (port_size == 1 && vec_size > 0))
                                 {
                                    res_or_conditions +=
                                        "\"" +
                                        NumberToBinaryString(llabs(std::stoll(*in_or_conditions_tokens_it)),
                                                             port_size) +
                                        "\"";
                                 }
                                 else
                                 {
                                    res_or_conditions += "'" + *in_or_conditions_tokens_it + "'";
                                 }
                              }
                              if(has_stage)
                              {
                                 res_or_conditions += ")";
                              }
                           }
                           if(need_parenthesis)
                           {
                              res_or_conditions = "(" + res_or_conditions + ")";
                           }
                           indented_output_stream->Append(res_or_conditions);
                        }
                        ++current_input_it;
                     }
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Considered port " + port_name);
                  }
                  indented_output_stream->Append(") then\n");
               }
               indented_output_stream->Indent();
            }
            if(single_proc || output_index == mod->get_out_port_size())
            {
               indented_output_stream->Append("next_state <= " + next_state + ";\n");
               if(fsm_stage_i.size() && dummy_states.find(next_state) == dummy_states.end())
               {
                  indented_output_stream->Append("next_stages <= current_stages(" + std::to_string(nStages - 2) +
                                                 " downto 0) & '0';\n");
               }
            }
            for(unsigned int i2 = 0; i2 < mod->get_out_port_size(); i2++)
            {
               if(mod->get_out_port(i2)->get_id() == PRESENT_STATE_PORT_NAME)
               {
                  continue;
               }
               if(mod->get_out_port(i2)->get_id() == NEXT_STATE_PORT_NAME)
               {
                  continue;
               }
               if(transition_outputs[i2] != "-")
               {
                  std::string port_name = HDL_manager::convert_to_identifier(mod->get_out_port(i2)->get_id());
                  if(single_proc || output_index == i2)
                  {
                     if(transition_outputs[i2] == "2")
                     {
                        indented_output_stream->Append(port_name + " <= 'X';\n");
                     }
                     else
                     {
                        if(bypass_signals.find(i2) == bypass_signals.end() ||
                           bypass_signals.find(i2)->second.find(present_state) == bypass_signals.find(i2)->second.end())
                        {
                           if(transition_outputs[i2] == "0" || transition_outputs[i2] == "1")
                           {
                              if(transition_outputs[i2] == "1" && stages_relations_out.count(present_state) &&
                                 stages_relations_out.at(present_state).count(static_cast<int>(i2)))
                              {
                                 indented_output_stream->Append(
                                     port_name + " <= current_stages(" +
                                     std::to_string(stages_relations_out.at(present_state).at(static_cast<int>(i2))) +
                                     ");\n");
                              }
                              else
                              {
                                 indented_output_stream->Append(port_name + " <= '" + transition_outputs[i2] + "';\n");
                              }
                           }
                           else
                           {
                              auto done_ind = static_cast<unsigned>(std::stoi(transition_outputs[i2]));
                              THROW_ASSERT(done_ind > 2, "unexpected value");
                              done_ind -= 3;
                              if(done_ind < mod->get_in_port_size())
                              {
                                 indented_output_stream->Append(
                                     port_name + " <= " +
                                     HDL_manager::convert_to_identifier(mod->get_in_port(done_ind)->get_id()) + ";\n");
                              }
                              else
                              {
                                 THROW_ERROR("unexpected output " + transition_outputs[i2]);
                              }
                           }
                        }
                        else
                        {
                           indented_output_stream->Append(port_name + " <= ");
                           for(const auto& stateIns : bypass_signals.find(i2)->second)
                           {
                              if(stateIns.first != present_state)
                              {
                                 continue;
                              }
                              bool first_i = true;
                              for(const auto& in : stateIns.second)
                              {
                                 if(first_i)
                                 {
                                    first_i = false;
                                 }
                                 else
                                 {
                                    indented_output_stream->Append(" or ");
                                 }
                                 auto in_port_name = HDL_manager::convert_to_identifier(mod->get_in_port(in)->get_id());
                                 indented_output_stream->Append(in_port_name);
                              }
                           }
                           indented_output_stream->Append(";\n");
                        }
                     }
                  }
               }
            }
            indented_output_stream->Deindent();
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Written transition " + state_transitions[i]);
         }
         if(!unique_transition)
         {
            indented_output_stream->Append("end if;\n");
            indented_output_stream->Deindent();
         }
      }
      else
      {
         indented_output_stream->Deindent();
      }
      if(reset_state == present_state)
      {
         indented_output_stream->Append("end if;\n");
         indented_output_stream->Deindent();
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--");
   }

   /// really useful for one-hot encoding
   indented_output_stream->Append("when others =>\n");
   for(unsigned int i = 0; i < mod->get_out_port_size(); i++)
   {
      if(mod->get_out_port(i)->get_id() == PRESENT_STATE_PORT_NAME)
      {
         continue;
      }
      if(mod->get_out_port(i)->get_id() == NEXT_STATE_PORT_NAME)
      {
         continue;
      }
      if(starts_with(mod->get_out_port(i)->get_id(), "selector_MUX") ||
         starts_with(mod->get_out_port(i)->get_id(), "wrenable_reg"))
      {
         auto port_name = HDL_manager::convert_to_identifier(mod->get_out_port(i)->get_id());
         if((single_proc || output_index == i) &&
            (parameters->IsParameter("enable-FSMX") && parameters->GetParameter<int>("enable-FSMX") == 1))
         {
            indented_output_stream->Append("  " + port_name + " <= 'X';\n");
         }
      }
   }

   indented_output_stream->Deindent();
   indented_output_stream->Append("end case;\n");
   if(has_stall_port)
   {
      /// a stall freezes the pipeline: state and stages hold, the commands are suppressed and the stallable units
      /// stall too
      indented_output_stream->Append("if(" STALL_PORT_NAME " = '1') then\n");
      indented_output_stream->Indent();
      indented_output_stream->Append("next_state <= present_state;\n");
      indented_output_stream->Append("next_stages <= present_stages;\n");
      for(const auto gated : stall_gated_outputs)
      {
         THROW_ASSERT(gated < mod->get_out_port_size(), "unexpected stall output");
         indented_output_stream->Append(HDL_manager::convert_to_identifier(mod->get_out_port(gated)->get_id()) +
                                        " <= '0';\n");
      }
      if(stall_selector_output >= 0)
      {
         indented_output_stream->Append(
             HDL_manager::convert_to_identifier(
                 mod->get_out_port(static_cast<unsigned int>(stall_selector_output))->get_id()) +
             " <= '1';\n");
      }
      indented_output_stream->Deindent();
      indented_output_stream->Append("end if;\n");
   }
   indented_output_stream->Deindent();
   indented_output_stream->Append("end process;\n");
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Written transition output function");
}

void VHDL_writer::write_assign(const std::string&, const std::string&)
{
   THROW_ERROR("Not yet implemented");
}

void VHDL_writer::write_NP_functionalities(const structural_objectRef& cir)
{
   auto* mod = GetPointer<module_o>(cir);
   THROW_ASSERT(mod, "Expected a component object");
   const auto np = mod->get_NP_functionality();
   THROW_ASSERT(np, "NP Behavioral description is missing for module: " + HDL_manager::get_mod_typename(cir));
   auto beh_desc = np->get_NP_functionality(NP_functionality::VHDL_PROVIDED);
   THROW_ASSERT(beh_desc != "",
                "VHDL behavioral description is missing for module: " + HDL_manager::get_mod_typename(cir));
   /// manage reset by preprocessing the behavioral description
   if(!parameters->getOption<bool>(OPT_reset_level))
   {
      boost::replace_all(beh_desc, "1RESET_VALUE", RESET_PORT_NAME " = '0'");
   }
   else
   {
      boost::replace_all(beh_desc, "1RESET_VALUE", RESET_PORT_NAME " = '1'");
   }
   if(parameters->getOption<bool>(OPT_reg_init_value))
   {
      boost::replace_all(beh_desc, "1INIT_ZERO_VALUEb", ":= '0'");
      boost::replace_all(beh_desc, "1INIT_ZERO_VALUE", ":= (others => '0')");
   }
   else
   {
      boost::replace_all(beh_desc, "1INIT_ZERO_VALUEb", "");
      boost::replace_all(beh_desc, "1INIT_ZERO_VALUE", "");
   }
   indented_output_stream->Append(beh_desc);
}

void VHDL_writer::write_port_decl_header()
{
   indented_output_stream->Append("port (\n");
   indented_output_stream->Indent();
}

void VHDL_writer::write_port_decl_tail()
{
   indented_output_stream->Deindent();
   indented_output_stream->Append("\n);\n");
}

void VHDL_writer::write_module_parametrization_decl(const structural_objectRef& cir)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Writing generics of entity " + cir->get_id());
   THROW_ASSERT(cir->get_kind() == module_o_K, "Expected a component got something different");
   auto* mod = GetPointer<module_o>(cir);
   bool first_it = true;
   /// writing memory-related parameters
   if(mod->ExistsParameter(MEMORY_PARAMETER) and mod->GetParameter(MEMORY_PARAMETER) != "")
   {
      indented_output_stream->Append("generic(\n");
      std::string memory_str = mod->GetParameter(MEMORY_PARAMETER);
      std::vector<std::string> mem_tag = string_to_container<std::vector<std::string>>(memory_str, ";");
      for(const auto& i : mem_tag)
      {
         std::vector<std::string> mem_add = string_to_container<std::vector<std::string>>(i, "=");
         THROW_ASSERT(mem_add.size() == 2, "malformed address");
         if(first_it)
         {
            first_it = false;
         }
         else
         {
            indented_output_stream->Append(";\n");
         }
         std::string name = mem_add[0];
         std::string value = mem_add[1];
         auto binary_value = NumberToBinaryString(std::stoull(value));
         indented_output_stream->Append("  " + name + ": integer := " + value);
      }
   }

   const NP_functionalityRef& np = mod->get_NP_functionality();
   if(np)
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Considering parameters");
      std::vector<std::pair<std::string, structural_objectRef>> library_parameters;
      mod->get_NP_library_parameters(cir, library_parameters);
      if(library_parameters.size() and first_it)
      {
         indented_output_stream->Append("generic(\n");
      }
      for(const auto& library_parameter : library_parameters)
      {
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Considering parameter " + library_parameter.first);
         if(first_it)
         {
            first_it = false;
         }
         else
         {
            indented_output_stream->Append(";\n");
         }
         const std::string& name = library_parameter.first;
         structural_objectRef obj = library_parameter.second;
         if(obj)
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Object of type " + obj->get_kind_text());
            structural_type_descriptor::s_type type = obj->get_typeRef()->type;
            if((type == structural_type_descriptor::VECTOR_INT || type == structural_type_descriptor::VECTOR_UINT ||
                type == structural_type_descriptor::VECTOR_REAL))
            {
               indented_output_stream->Append(std::string(" ") +
                                              HDL_manager::convert_to_identifier(BITSIZE_PREFIX + name) +
                                              ": integer := " + STR(obj->get_typeRef()->size));
               indented_output_stream->Append(";\n " + HDL_manager::convert_to_identifier(NUM_ELEM_PREFIX + name) +
                                              ": integer := " + STR(obj->get_typeRef()->vector_size));
            }
            else
            {
               indented_output_stream->Append(std::string(" ") +
                                              HDL_manager::convert_to_identifier(BITSIZE_PREFIX + name) +
                                              ": integer := " + STR(GET_TYPE_SIZE(obj)));
               if(obj->get_kind() == port_vector_o_K)
               {
                  indented_output_stream->Append(";\n " + HDL_manager::convert_to_identifier(PORTSIZE_PREFIX + name) +
                                                 ": integer := " + STR(get_vhdl_ports_size(obj)));
               }
            }
         }
         else
         {
            const auto parameter = mod->GetDefaultParameter(name);
            const auto parameter_type = mod->get_parameter_type(TM, name);
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "---Parameter " + name + " has default value " + parameter);
            switch(parameter_type)
            {
               case structural_type_descriptor::INT:
               {
                  indented_output_stream->Append(" " + name + ": integer := " + parameter);
                  break;
               }
               case structural_type_descriptor::OTHER:
               {
                  indented_output_stream->Append(" " + name + ": string");
                  break;
               }
               case structural_type_descriptor::VECTOR_BOOL:
               {
                  indented_output_stream->Append(" " + name + ": std_logic_vector");
                  break;
               }
               case structural_type_descriptor::REAL:
               {
                  indented_output_stream->Append(" " + name + ": real");
                  break;
               }
               case structural_type_descriptor::BOOL:
               case structural_type_descriptor::UINT:
               case structural_type_descriptor::USER:
               case structural_type_descriptor::VECTOR_INT:
               case structural_type_descriptor::VECTOR_UINT:
               case structural_type_descriptor::VECTOR_REAL:
               case structural_type_descriptor::VECTOR_USER:
               case structural_type_descriptor::UNKNOWN:
               default:
                  THROW_UNREACHABLE("");
            }
         }
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Considered parameter " + library_parameter.first);
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Considered parameters");
      /// in case first_it is false at least one parameter has used.
   }
   if(!first_it)
   {
      indented_output_stream->Append(");\n");
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Written generics of entity " + cir->get_id());
}

bool VHDL_writer::check_keyword(const std::string& id) const
{
   return check_keyword_vhdl(id);
}

bool VHDL_writer::check_keyword_vhdl(const std::string& id)
{
   return keywords.count(boost::to_upper_copy(id));
}

void VHDL_writer::WriteBuiltin_ASSIGN_GATE_STD(const structural_objectConstRef component)
{
   const auto mod = GetPointer<const module_o>(component);
   const auto object_bounded =
       GetPointer<const port_o>(mod->get_out_port(0))->find_bounded_object(component->get_owner());
   THROW_ASSERT(mod->get_out_port_size() == 1,
                component->get_path() + " has " + STR(mod->get_out_port_size()) + " output ports");
   THROW_ASSERT(mod->get_in_port_size() == 1, "ASSIGN_GATE has more than one input");
   indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_id()) + " <= ");
   auto assign_in_port = mod->get_in_port(0);
   if(assign_in_port->get_kind() == port_o_K)
   {
      THROW_ASSERT(GetPointer<port_o>(assign_in_port)->find_bounded_object(component->get_owner()),
                   "does not have a structural object connected to the input");
      const auto in_object_bounded = GetPointer<port_o>(assign_in_port)->find_bounded_object(component->get_owner());
      if(in_object_bounded->get_kind() == constant_o_K)
      {
         indented_output_stream->Append(getConstantStringValue(in_object_bounded));
      }
      else
      {
         indented_output_stream->Append(HDL_manager::convert_to_identifier(in_object_bounded->get_id()));
         if(object_bounded->get_typeRef()->type == structural_type_descriptor::BOOL &&
            ((in_object_bounded->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL &&
              in_object_bounded->get_typeRef()->size == 1) ||
             (in_object_bounded->get_typeRef()->type == structural_type_descriptor::UINT &&
              in_object_bounded->get_typeRef()->size == 1) ||
             (in_object_bounded->get_typeRef()->type == structural_type_descriptor::INT &&
              in_object_bounded->get_typeRef()->size == 1)))
         {
            indented_output_stream->Append("(0)");
         }
      }
   }
   else
   {
      THROW_UNREACHABLE("");
   }

   indented_output_stream->Append(";\n");
}

void VHDL_writer::WriteBuiltin(const structural_objectConstRef component)
{
   auto component_type_name = GET_TYPE_NAME(component);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "-->Writing builtin component " + component->get_path() + " of type " + component_type_name);
   std::string operand;
   if(component_type_name == OR_GATE_STD)
   {
      operand = "or";
   }
   else if(component_type_name == AND_GATE_STD)
   {
      operand = "and";
   }
   else if(component_type_name == NOT_GATE_STD)
   {
      operand = "not";
   }
   else if(component_type_name == ASSIGN_GATE_STD)
   {
      WriteBuiltin_ASSIGN_GATE_STD(component);
      return;
   }
   else
   {
      THROW_UNREACHABLE(component_type_name);
   }
   const auto mod = GetPointer<const module_o>(component);
   THROW_ASSERT(mod, component->get_path() + " is not a module");
   THROW_ASSERT(GetPointer<const port_o>(mod->get_out_port(0)), "Not a port");
   const auto object_bounded =
       GetPointer<const port_o>(mod->get_out_port(0))->find_bounded_object(component->get_owner());
   THROW_ASSERT(object_bounded, "Object bounded to output not found");
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "Output bounded object is " + object_bounded->get_path());
   THROW_ASSERT(mod->get_out_port_size() == 1,
                component->get_path() + " has " + STR(mod->get_out_port_size()) + " output ports");
   indented_output_stream->Append(HDL_manager::convert_to_identifier(object_bounded->get_id()) + " <= ");
   if(component_type_name == NOT_GATE_STD)
   {
      indented_output_stream->Append(operand + " ");
   }
   for(unsigned int i = 0; i < mod->get_in_port_size(); i++)
   {
      if(i != 0)
      {
         indented_output_stream->Append(" " + operand + " ");
      }
      if(mod->get_in_port(i)->get_kind() == port_o_K)
      {
         const auto in_object_bounded =
             GetPointer<port_o>(mod->get_in_port(i))->find_bounded_object(component->get_owner());
         indented_output_stream->Append(HDL_manager::convert_to_identifier(in_object_bounded->get_id()));
      }
      else if(mod->get_in_port(i)->get_kind() == port_vector_o_K)
      {
         const auto port = GetPointer<port_o>(mod->get_in_port(i));
         const auto in_object_bounded = port->find_bounded_object(component);
         if(in_object_bounded)
         {
            indented_output_stream->Append(HDL_manager::convert_to_identifier(in_object_bounded->get_id()));
         }
         else
         {
            auto n_ports = port->get_ports_size();
            for(decltype(n_ports) port_index = 0; port_index < n_ports; port_index++)
            {
               if(i != 0 or port_index != 0)
               {
                  indented_output_stream->Append(" " + operand + " ");
               }
               const auto vec_in_object_bounded = GetPointer<port_o>(port->get_port(port_index))->find_bounded_object();
               THROW_ASSERT(vec_in_object_bounded, "");
               indented_output_stream->Append(HDL_manager::convert_to_identifier(vec_in_object_bounded->get_id()));
            }
         }
      }
      else
      {
         THROW_UNREACHABLE("");
      }
   }
   indented_output_stream->Append(";\n");
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "<--Written builtin component " + component->get_path() + " of type " + component_type_name);
}

void VHDL_writer::write_header(bool isLib)
{
   if(!isLib)
   {
      /// the package need to be written just once
      indented_output_stream->Append("\n");
      indented_output_stream->Append("library IEEE;\n");
      indented_output_stream->Append("use IEEE.numeric_std.all;\n");
      indented_output_stream->Append("\n");
      indented_output_stream->Append("package panda_pkg is\n");
      indented_output_stream->Append("   function resize_signed(input : signed; size : integer) return signed;\n");
      indented_output_stream->Append("end;\n");
      indented_output_stream->Append("\n");
      indented_output_stream->Append("package body panda_pkg is\n");
      indented_output_stream->Append("   function resize_signed(input : signed; size : integer) return signed is\n");
      indented_output_stream->Append("   begin\n");
      indented_output_stream->Append("     if(size > input'length) then\n");
      indented_output_stream->Append("       return resize(input, size);\n");
      indented_output_stream->Append("     else\n");
      indented_output_stream->Append("       return input(size-1+input'right downto input'right);\n");
      indented_output_stream->Append("     end if;\n");
      indented_output_stream->Append("   end function;\n");
      indented_output_stream->Append("end package body;\n");
      indented_output_stream->Append("\n");
   }
}
