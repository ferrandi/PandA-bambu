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
 * @file conn_binding.cpp
 * @brief Class implementation of the interconnection binding data structure.
 *
 *
 * @author Christian Pilato <pilato@elet.polimi.it>
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 *
 */

#include "conn_binding.hpp"

#include "Parameter.hpp"
#include "allocation.hpp"
#include "allocation_information.hpp"
#include "behavioral_helper.hpp"
#include "commandport_obj.hpp"
#include "conn_binding_creator.hpp"
#include "connection_obj.hpp"
#include "conv_conn_obj.hpp"
#include "dataport_obj.hpp"
#include "dbgPrintHelper.hpp"
#include "fu_binding.hpp"
#include "function_behavior.hpp"
#include "funit_obj.hpp"
#include "generic_obj.hpp"
#include "hls.hpp"
#include "hls_device.hpp"
#include "hls_manager.hpp"
#include "ir_helper.hpp"
#include "ir_manager.hpp"
#include "ir_node.hpp"
#include "multi_unbounded_obj.hpp"
#include "mux_conn.hpp"
#include "mux_obj.hpp"
#include "string_manipulation.hpp"
#include "structural_manager.hpp"
#include "structural_objects.hpp"
#include "technology_manager.hpp"
#include "technology_node.hpp"

#include "custom_set.hpp"
#include <algorithm>
#include <list>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#define CONN_COLUMN_SIZE 40

namespace
{
   ir_nodeConstRef getCallPredicate(const ir_nodeConstRef& node)
   {
      if(const auto* gc = GetPointer<const call_stmt>(node))
      {
         return gc->predicate;
      }
      if(const auto* ga = GetPointer<const assign_stmt>(node))
      {
         if(ga->op1->get_kind() == call_node_K)
         {
            return ga->predicate;
         }
      }
      return {};
   }

   /// Orders structural objects by hierarchical path: names generated while iterating a container keyed by
   /// structural objects must not depend on heap addresses.
   struct structural_object_path_less
   {
      bool operator()(const structural_objectRef& lhs, const structural_objectRef& rhs) const
      {
         const auto lhs_path = lhs->get_path();
         const auto rhs_path = rhs->get_path();
         return lhs_path != rhs_path ? lhs_path < rhs_path : lhs.get() < rhs.get();
      }
   };
} // namespace

unsigned conn_binding::unique_id = 0;

conn_binding::conn_binding(const BehavioralHelperConstRef _BH, const ParameterConstRef _parameters)
    : parameters(_parameters),
      debug_level(_parameters->get_class_debug_level(GET_CLASS(*this))),
      output_level(_parameters->getOption<int>(OPT_output_level)),
      BH(_BH)
{
}

conn_bindingRef conn_binding::create_conn_binding(const HLS_managerRef, const hlsRef,
                                                  const BehavioralHelperConstRef _BH,
                                                  const ParameterConstRef _parameters)
{
   return conn_bindingRef(new conn_binding(_BH, _parameters));
}

generic_objRef conn_binding::get_port(unsigned int var, conn_binding::direction_type dir)
{
   switch(dir)
   {
      case IN:
         THROW_ASSERT(input_ports.count(var), "Data port not stored into conn_binding class");
         return input_ports[var];
      case OUT:
         THROW_ASSERT(output_ports.count(var), "Data port not stored into conn_binding class");
         return output_ports[var];
      default:
         THROW_ERROR("Port kind not allowed");
   }
   return generic_objRef();
}

void conn_binding::add_data_transfer(const generic_objRef op1, const generic_objRef op2, unsigned int operand,
                                     unsigned int port_index, data_transfer data)
{
   conn_variables[ConnectionTarget(op2, operand, port_index)][op1].insert(data);
}

const std::map<conn_binding::ConnectionTarget, conn_binding::ConnectionSources>&
conn_binding::get_data_transfers() const
{
   return conn_variables;
}

void conn_binding::AddConnectionCB(const generic_objRef op1, const generic_objRef op2, unsigned int operand,
                                   unsigned int port_index, connection_objRef conn)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "---Adding connection " + op1->get_string() + " " + op2->get_string() + " " + STR(operand) + " " +
                      STR(port_index));
   conn_implementation[connection(op1, op2, operand, port_index)] = conn;
}

generic_objRef conn_binding::bind_port(unsigned int var, conn_binding::direction_type dir)
{
   switch(dir)
   {
      case IN:
      {
         if(input_ports.count(var) == 0)
         {
            input_ports[var] =
                generic_objRef(new dataport_obj("IN_PORT_" + BH->PrintVariable(var), 0, BH->is_int(var)));
         }
         return input_ports[var];
      }
      case OUT:
      {
         if(output_ports.count(var) == 0)
         {
            output_ports[var] =
                generic_objRef(new dataport_obj("OUT_PORT_" + BH->PrintVariable(var), 0, BH->is_int(var)));
         }
         return output_ports[var];
      }
      default:
         THROW_ERROR("Port kind not allowed");
   }
   return generic_objRef();
}

generic_objRef conn_binding::bind_command_port(gc_vertex_descriptor ver, conn_binding::direction_type dir,
                                               unsigned int mode, const OpGraph& g)
{
   switch(dir)
   {
      case IN:
      {
         if(command_input_ports.count(std::make_pair(ver, mode)) == 0)
         {
            command_input_ports[std::make_pair(ver, mode)] = generic_objRef(new commandport_obj(
                ver, mode, "IN_" + commandport_obj::get_mode_string(mode) + "_" + g.CGetNodeInfo(ver).vertex_name));
         }
         return command_input_ports[std::make_pair(ver, mode)];
      }
      case OUT:
      {
         if(command_output_ports.count(ver) == 0)
         {
            command_output_ports[ver] = generic_objRef(new commandport_obj(
                ver, mode, "OUT_" + commandport_obj::get_mode_string(mode) + "_" + g.CGetNodeInfo(ver).vertex_name));
         }
         return command_output_ports[ver];
      }
      default:
         THROW_ERROR("Port kind not allowed");
   }
   return generic_objRef();
}

generic_objRef conn_binding::bind_selector_port(conn_binding::direction_type dir, unsigned int mode,
                                                const generic_objRef elem, unsigned int op)
{
   if(selectors.find(dir) == selectors.end() or selectors[dir].find(std::make_pair(elem, op)) == selectors[dir].end())
   {
      selectors[dir][std::make_pair(elem, op)] =
          generic_objRef(new commandport_obj(elem, mode,
                                             (dir == IN ? "IN_" : "OUT_") + elem->get_string() + "_" +
                                                 commandport_obj::get_mode_string(mode) + "_" + STR(op)));
   }
   return selectors[dir][std::make_pair(elem, op)];
}

generic_objRef conn_binding::bind_timed_capture(gc_vertex_descriptor op, unsigned int latency, unsigned int capacity,
                                                unsigned int bitsize, const std::string& operation_name)
{
   THROW_ASSERT(latency > 0 && capacity > 0, "Timed capture requires a positive delay and capacity");
   const auto existing = timed_captures.find(op);
   if(existing != timed_captures.end())
   {
      THROW_ASSERT(timed_capture_parameters.at(op).latency == latency &&
                       timed_capture_parameters.at(op).capacity == capacity &&
                       timed_capture_parameters.at(op).bitsize == bitsize,
                   "Timed capture metadata changed between FSM start states");
      return existing->second;
   }
   const auto adapter =
       generic_objRef(new generic_obj(generic_obj::CONNECTION_ELEMENT, "timed_capture_" + operation_name));
   timed_captures[op] = adapter;
   timed_capture_parameters[op] = {latency, capacity, bitsize};
   return adapter;
}

generic_objRef conn_binding::get_timed_capture(gc_vertex_descriptor op) const
{
   const auto it = timed_captures.find(op);
   return it == timed_captures.end() ? generic_objRef() : it->second;
}

generic_objRef conn_binding::bind_result_forwarding(gc_vertex_descriptor op, unsigned int reg, unsigned int bitsize,
                                                    const std::string& operation_name)
{
   const auto key = std::make_pair(op, reg);
   const auto existing = result_forwarding.find(key);
   if(existing != result_forwarding.end())
   {
      return existing->second.first;
   }
   const auto adapter = generic_objRef(
       new generic_obj(generic_obj::CONNECTION_ELEMENT, "result_forwarding_" + operation_name + "_" + STR(reg)));
   result_forwarding.emplace(key, std::make_pair(adapter, bitsize));
   return adapter;
}

void conn_binding::bind_input_hold_group(const generic_objRef selector, const generic_objRef fu_unit,
                                         unsigned int selector_window)
{
   THROW_ASSERT(selector, "Input hold group requires a launch selector");
   THROW_ASSERT(fu_unit, "Input hold group requires a functional unit");
   input_hold_groups.push_back({selector, fu_unit, selector_window, {}});
}

generic_objRef conn_binding::bind_stallable_fu_input(const generic_objRef fu_unit)
{
   THROW_ASSERT(fu_unit, "Stallable FU binding requires a unit");
   if(!stallable_selector)
   {
      const auto group = generic_objRef(new generic_obj(generic_obj::CONNECTION_ELEMENT, "stallable_fus"));
      stallable_selector = bind_selector_port(IN, commandport_obj::SELECTOR, group, 0);
   }
   if(std::find(stallable_fu_units.begin(), stallable_fu_units.end(), fu_unit) == stallable_fu_units.end())
   {
      stallable_fu_units.push_back(fu_unit);
   }
   return stallable_selector;
}

generic_objRef conn_binding::bind_own_stall_selector(const generic_objRef fu_unit)
{
   THROW_ASSERT(fu_unit, "Stallable FU binding requires a unit");
   const auto own = own_stall_selectors.find(fu_unit);
   if(own != own_stall_selectors.end())
   {
      return own->second;
   }
   const auto group =
       generic_objRef(new generic_obj(generic_obj::CONNECTION_ELEMENT, "stall_" + fu_unit->get_string()));
   const auto selector = bind_selector_port(IN, commandport_obj::SELECTOR, group, 0);
   own_stall_selectors.emplace(fu_unit, selector);
   if(std::find(stallable_fu_units.begin(), stallable_fu_units.end(), fu_unit) == stallable_fu_units.end())
   {
      stallable_fu_units.push_back(fu_unit);
   }
   return selector;
}

bool conn_binding::is_launch_element(const generic_objRef& elem) const
{
   for(const auto& capture : timed_captures)
   {
      if(capture.second == elem)
      {
         return true;
      }
   }
   return std::any_of(input_hold_groups.begin(), input_hold_groups.end(),
                      [&](const InputHoldGroup& group) { return group.selector == elem; });
}

bool conn_binding::is_stallable_fu_bound(const generic_objRef fu_unit) const
{
   return std::find(stallable_fu_units.begin(), stallable_fu_units.end(), fu_unit) != stallable_fu_units.end();
}

structural_objectRef conn_binding::get_input_hold_input(const structural_objectRef fu_input) const
{
   const auto it = input_hold_inputs.find(fu_input);
   return it == input_hold_inputs.end() ? structural_objectRef{} : it->second;
}

generic_objRef conn_binding::bind_selector_port(conn_binding::direction_type dir, unsigned int mode,
                                                gc_vertex_descriptor cond, const OpGraph& data)
{
   if(activation_ports.find(cond) != activation_ports.end() and
      activation_ports[cond].find(dir) != activation_ports[cond].end())
   {
      return activation_ports[cond][dir];
   }
   generic_objRef port =
       generic_objRef(new commandport_obj(cond, mode,
                                          (dir == IN ? "IN_" : "OUT_") + commandport_obj::get_mode_string(mode) + "_" +
                                              data.CGetNodeInfo(cond).vertex_name));
   activation_ports[cond][dir] = port;
   return selectors[dir][std::make_pair(port, 0)] = port;
}

bool conn_binding::check_pv_allconnected(structural_objectRef port_i)
{
   bool allconnected = true;
   for(unsigned int p = 0; p < GetPointer<port_o>(port_i)->get_ports_size() && allconnected; ++p)
   {
      structural_objectRef port_d = GetPointer<port_o>(port_i)->get_port(p);
      if(!GetPointer<port_o>(port_d)->find_bounded_object())
      {
         allconnected = false;
      }
   }

   return allconnected;
}

void conn_binding::add_to_SM(const HLS_managerRef HLSMgr, const hlsRef HLS, const structural_managerRef SM)
{
   add_input_holds(HLS, SM);

   /// add command ports
   add_command_ports(HLSMgr, HLS, SM);
   connect_input_hold_launches(SM);
   connect_stallable_fu_inputs(SM);

   /// add result capture adapters for co-started pipelined operations
   add_timed_captures(HLSMgr, HLS, SM);

   for(const auto& forwarding : result_forwarding)
   {
      const auto TM = HLS->HLS_D->get_technology_manager();
      const auto mux = SM->add_module_from_technology_library(forwarding.second.first->get_string(), MUX2_GATE_STD,
                                                              TM->get_library(MUX2_GATE_STD), SM->get_circ(), TM);
      mux->find_member("in1", port_o_K, mux)->type_resize(forwarding.second.second);
      mux->find_member("in2", port_o_K, mux)->type_resize(forwarding.second.second);
      mux->find_member("out1", port_o_K, mux)->type_resize(forwarding.second.second);
      const auto done = activation_ports.at(forwarding.first.first).at(OUT)->get_structural_obj();
      const auto done_signal = GetPointer<port_o>(done)->find_bounded_object();
      SM->add_connection(done_signal ? done_signal : done, mux->find_member("sel", port_o_K, mux));
      forwarding.second.first->set_structural_obj(mux);
   }

   /// add sparse logic
   INDENT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "-->Adding sparse logic to the datapath");
   add_sparse_logic_dp(HLS, SM, HLSMgr);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "<--");

#if HAVE_ASSERTS
   const auto connection_type = HLS->Param->getOption<HLSFlowStep_Type>(OPT_datapath_interconnection_algorithm);
   /// up to now, circuit is general about interconnections. Now, proper interconnection architecture will be executed
   THROW_ASSERT(connection_type == HLSFlowStep_Type::MUX_INTERCONNECTION_BINDING, "Unexpected interconnection binding");
#endif
   INDENT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "-->Datapath interconnection using mux architecture");
   mux_connection(HLS, SM);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "<--");

   const auto circuit = SM->get_circ();
   std::map<unsigned long long, structural_objectRef> null_values;
   for(unsigned int i = 0; i < GetPointer<module_o>(circuit)->get_internal_objects_size(); i++)
   {
      auto curr_gate = GetPointer<module_o>(circuit)->get_internal_object(i);
      if(!GetPointer<module_o>(curr_gate) || GetPointer<module_o>(curr_gate)->get_id() == "scheduler_kernel")
      {
         continue;
      }
      for(unsigned int j = 0; j < GetPointer<module_o>(curr_gate)->get_in_port_size(); j++)
      {
         structural_objectRef port_i = GetPointer<module_o>(curr_gate)->get_in_port(j);
         if((port_i->get_kind() == port_o_K || port_i->get_kind() == port_vector_o_K) &&
            GetPointer<port_o>(port_i)->find_bounded_object())
         {
            continue;
         }
         if(port_i->get_kind() == port_vector_o_K && check_pv_allconnected(port_i))
         {
            continue;
         }
         if(port_i->get_kind() == port_vector_o_K)
         {
            for(unsigned int p = 0; p < GetPointer<port_o>(port_i)->get_ports_size(); ++p)
            {
               const auto port_d = GetPointer<port_o>(port_i)->get_port(p);
               const auto bw = GET_TYPE_SIZE(port_d);
               if(null_values.find(bw) == null_values.end())
               {
                  structural_type_descriptorRef bool_type(new structural_type_descriptor("bool", bw));
                  const auto const_obj = SM->add_constant("null_value_" + STR(bw), circuit, bool_type, STR(0));
                  null_values[bw] = const_obj;
               }
               if(!GetPointer<port_o>(port_d)->find_bounded_object())
               {
                  SM->add_connection(port_d, null_values[bw]);
               }
            }
         }
         else
         {
            auto bw = GET_TYPE_SIZE(port_i);
            if(null_values.find(bw) == null_values.end())
            {
               structural_type_descriptorRef bool_type(new structural_type_descriptor("bool", bw));
               const auto const_obj = SM->add_constant("null_value_" + STR(bw), circuit, bool_type, STR(0));
               null_values[bw] = const_obj;
            }
            SM->add_connection(port_i, null_values[bw]);
         }
      }
      for(unsigned int j = 0; j < GetPointer<module_o>(curr_gate)->get_out_port_size(); j++)
      {
         const auto port_out = GetPointer<module_o>(curr_gate)->get_out_port(j);
         if((port_out->get_kind() == port_o_K || port_out->get_kind() == port_vector_o_K) &&
            GetPointer<port_o>(port_out)->find_bounded_object())
         {
            continue;
         }
         if(port_out->get_kind() == port_vector_o_K && check_pv_allconnected(port_out))
         {
            continue;
         }

         if(port_out->get_kind() == port_vector_o_K)
         {
            for(unsigned int p = 0; p < GetPointer<port_o>(port_out)->get_ports_size(); ++p)
            {
               const auto port_d = GetPointer<port_o>(port_out)->get_port(p);
               if(!GetPointer<port_o>(port_d)->find_bounded_object())
               {
                  const auto name = "null_out_signal_" + port_out->get_owner()->get_id() + "_" + port_out->get_id() +
                                    "_" + port_d->get_id();
                  const auto sign = SM->add_sign(name, circuit, port_d->get_typeRef());
                  SM->add_connection(port_d, sign);
               }
            }
         }
         else if(port_out->get_kind() == port_o_K)
         {
            const auto name = "null_out_signal_" + port_out->get_owner()->get_id() + "_" + port_out->get_id();
            const auto sign = SM->add_sign(name, circuit, port_out->get_typeRef());
            SM->add_connection(port_out, sign);
         }
      }
   }
   command_predicates.clear();
}

void conn_binding::add_timed_captures(const HLS_managerRef, const hlsRef HLS, const structural_managerRef SM)
{
   if(timed_captures.empty())
   {
      return;
   }
   const auto TM = HLS->HLS_D->get_technology_manager();
   const auto circuit = SM->get_circ();
   const auto clock = circuit->find_member(CLOCK_PORT_NAME, port_o_K, circuit);
   const auto reset = circuit->find_member(RESET_PORT_NAME, port_o_K, circuit);
   THROW_ASSERT(clock && reset, "Timed capture requires datapath clock and reset ports");
   for(const auto& capture : timed_captures)
   {
      const auto op = capture.first;
      const auto& params = timed_capture_parameters.at(op);
      const auto module = SM->add_module_from_technology_library(capture.second->get_string(), "TIMED_CAPTURE",
                                                                 LIBRARY_STD, circuit, TM);
      module->SetParameter("LATENCY", STR(params.latency));
      module->SetParameter("CAPACITY", STR(params.capacity));
      SM->add_connection(clock, module->find_member(CLOCK_PORT_NAME, port_o_K, module));
      SM->add_connection(reset, module->find_member(RESET_PORT_NAME, port_o_K, module));
      auto launch = module->find_member("launch", port_o_K, module);
      auto consume = module->find_member("consume", port_o_K, module);
      auto data_in = module->find_member("in1", port_o_K, module);
      auto data_out = module->find_member("out1", port_o_K, module);
      THROW_ASSERT(launch && consume && data_in && data_out, "Malformed timed capture cell");
      data_in->type_resize(params.bitsize);
      data_out->type_resize(params.bitsize);
      capture.second->set_structural_obj(module);
   }
}

void conn_binding::add_input_holds(const hlsRef HLS, const structural_managerRef SM)
{
   if(input_hold_groups.empty())
   {
      return;
   }
   const auto TM = HLS->HLS_D->get_technology_manager();
   const auto circuit = SM->get_circ();
   const auto clock = circuit->find_member(CLOCK_PORT_NAME, port_o_K, circuit);
   const auto reset = circuit->find_member(RESET_PORT_NAME, port_o_K, circuit);
   THROW_ASSERT(clock && reset, "Input hold adapters require datapath clock and reset ports");
   for(auto& group : input_hold_groups)
   {
      const auto fu_module_ref = group.fu_unit->get_structural_obj();
      auto* fu_module = GetPointer<module_o>(fu_module_ref);
      const auto* fu_instance = GetPointer<funit_obj>(group.fu_unit);
      THROW_ASSERT(fu_module && fu_instance, "Pipelined FU has no physical module instance");
      for(unsigned int i = 0; i < fu_module->get_in_port_size(); ++i)
      {
         auto fu_input = fu_module->get_in_port(i);
         const auto port_id = fu_input->get_id();
         /// the PROXY_PREFIX ports connect the unit to a function shared through the proxies: they are not operands,
         /// and the caller at their other end already holds what it sends
         if(port_id == CLOCK_PORT_NAME || port_id == RESET_PORT_NAME || port_id == START_PORT_NAME ||
            port_id == STALL_PORT_NAME || starts_with(port_id, PROXY_PREFIX) ||
            GetPointer<port_o>(fu_input)->get_is_memory() || GetPointer<port_o>(fu_input)->get_is_global() ||
            GetPointer<port_o>(fu_input)->get_is_extern())
         {
            continue;
         }
         if(fu_input->get_kind() == port_vector_o_K)
         {
            const auto ports_size = GetPointer<port_o>(fu_input)->get_ports_size();
            THROW_ASSERT(ports_size != 0, "Empty vector input port on pipelined FU: " + fu_input->get_path());
            fu_input = GetPointer<port_o>(fu_input)->get_port(fu_instance->get_index() % ports_size);
         }
         const auto bitsize = GET_TYPE_SIZE(fu_input);
         const auto name =
             "input_hold_" + group.selector->get_string() + "_" + fu_input->get_id() + "_" + STR(unique_id++);
         const auto is_windowed = group.selector_window != 0 && starts_with(port_id, "sel_");
         const auto module = SM->add_module_from_technology_library(name, is_windowed ? "SELECTOR_HOLD" : "INPUT_HOLD",
                                                                    LIBRARY_STD, circuit, TM);
         module->SetParameter("BITSIZE_in1", STR(bitsize));
         if(is_windowed)
         {
            module->SetParameter("WINDOW", STR(group.selector_window));
         }
         const auto hold_clock = module->find_member(CLOCK_PORT_NAME, port_o_K, module);
         const auto hold_reset = module->find_member(RESET_PORT_NAME, port_o_K, module);
         const auto launch = module->find_member("launch", port_o_K, module);
         const auto hold_input = module->find_member("in1", port_o_K, module);
         const auto hold_output = module->find_member("out1", port_o_K, module);
         THROW_ASSERT(hold_clock && hold_reset && launch && hold_input && hold_output,
                      "Malformed INPUT_HOLD technology cell");
         hold_input->type_resize(bitsize);
         hold_output->type_resize(bitsize);
         SM->add_connection(clock, hold_clock);
         SM->add_connection(reset, hold_reset);
         /// the type of the cell output: a signed or unsigned signal would need a conversion on an output in VHDL
         const auto held_signal = SM->add_sign(name + "_out", circuit, hold_output->get_typeRef());
         SM->add_connection(hold_output, held_signal);
         SM->add_connection(held_signal, fu_input);
         input_hold_inputs[fu_input] = hold_input;
         group.launch_ports.push_back(launch);
      }
   }
}

void conn_binding::connect_input_hold_launches(const structural_managerRef SM)
{
   for(const auto& group : input_hold_groups)
   {
      const auto selector_it = selectors.at(IN).find(std::make_pair(group.selector, 0U));
      THROW_ASSERT(selector_it != selectors.at(IN).end(), "Missing INPUT_HOLD launch selector");
      const auto selector = selector_it->second->get_structural_obj();
      THROW_ASSERT(selector, "INPUT_HOLD launch selector was not materialized");
      for(const auto& launch : group.launch_ports)
      {
         SM->add_connection(launch, selector);
      }
   }
}

void conn_binding::connect_stallable_fu_inputs(const structural_managerRef SM)
{
   if(stallable_fu_units.empty())
   {
      return;
   }
   std::set<structural_objectRef> connected_stall_inputs;
   for(const auto& fu_unit : stallable_fu_units)
   {
      const auto own = own_stall_selectors.find(fu_unit);
      const auto selector_obj = own != own_stall_selectors.end() ? own->second : stallable_selector;
      THROW_ASSERT(selector_obj, "Stallable FU " + fu_unit->get_string() + " has no stall selector");
      const auto selector = selector_obj->get_structural_obj();
      THROW_ASSERT(selector, "Stallable FU selector was not materialized");
      const auto fu_module_ref = fu_unit->get_structural_obj();
      const auto fu_module = GetPointer<module_o>(fu_module_ref);
      if(!fu_module)
      {
         THROW_ERROR("Stallable functional unit " + fu_unit->get_string() + " must expose a scalar one-bit BOOL " +
                     "input named " + STALL_PORT_NAME);
      }
      const auto stall_input = fu_module->find_member(STALL_PORT_NAME, port_o_K, fu_module_ref);
      const auto stall_port = GetPointer<port_o>(stall_input);
      const auto stall_type = stall_port ? stall_port->get_typeRef() : structural_type_descriptorRef{};
      if(!stall_port || !stall_type || stall_port->get_port_direction() != port_o::IN ||
         stall_type->type != structural_type_descriptor::BOOL || stall_type->size != 1U ||
         stall_type->vector_size != 0U)
      {
         THROW_ERROR("Stallable functional unit " + fu_unit->get_string() + " must expose a scalar one-bit BOOL " +
                     "input named " + STALL_PORT_NAME);
      }
      if(connected_stall_inputs.insert(stall_input).second)
      {
         SM->add_connection(stall_input, selector);
      }
   }
}

void conn_binding::mux_connection(const hlsRef HLS, const structural_managerRef SM)
{
   structural_objectRef circuit = SM->get_circ();

   // CustomOrderedSet<std::pair<std::string, std::string> > already_considered;
   for(auto i = conn_implementation.begin(); i != conn_implementation.end(); ++i)
   {
      generic_objRef src = std::get<0>(i->first);
      generic_objRef tgt = std::get<1>(i->first);

      THROW_ASSERT(src, "a NULL src may come from uninitialized variables. Target: " + tgt->get_string());
      unsigned int operand = std::get<2>(i->first);
      unsigned int port_index = std::get<3>(i->first);
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                     "-->Creating CONNECTION between " + src->get_string() + " and " + tgt->get_string() + "(" +
                         STR(operand) + ":" + STR(port_index) + ")");

      structural_objectRef src_module = src->get_structural_obj();
      structural_objectRef tgt_module = tgt->get_structural_obj();
      THROW_ASSERT(src, "No source signal to " + tgt->get_string());
      structural_objectRef port_src, port_tgt;
      THROW_ASSERT(src_module, "No object associated to " + src->get_string());
      if(src_module->get_kind() == module_o_K)
      {
         auto* src_obj = GetPointer<module_o>(src_module);
         for(unsigned int ind = 0; ind < src_obj->get_out_port_size(); ind++)
         {
            auto curr_port = src_obj->get_out_port(ind);
            if(curr_port->get_id() == DONE_PORT_NAME)
            {
               continue;
            }
            if(GetPointer<port_o>(curr_port)->get_is_memory() || GetPointer<port_o>(curr_port)->get_is_global() ||
               GetPointer<port_o>(curr_port)->get_is_extern())
            {
               continue;
            }
            port_src = curr_port;
            if(port_src->get_kind() == port_vector_o_K)
            {
               port_src = GetPointer<port_o>(port_src)->get_port(GetPointer<funit_obj>(src)->get_index() %
                                                                 GetPointer<port_o>(port_src)->get_ports_size());
            }
            break;
         }
      }
      else if(src_module->get_kind() == port_o_K || src_module->get_kind() == port_vector_o_K)
      {
         port_src = src_module;
      }
      if(!port_src)
      {
         src_module->print(std::cerr);
         THROW_ERROR("source module does not have the expected return_port: " + src_module->get_id() + " - " +
                     src_module->get_path() + "\nCheck the module specification");
      }

      THROW_ASSERT(tgt_module, "No object associated to " + tgt->get_string());
      if(tgt_module->get_kind() == module_o_K)
      {
         auto* tgt_obj = GetPointer<module_o>(tgt_module);
         unsigned int num = 0;

         for(unsigned int ind = 0; ind < tgt_obj->get_in_port_size(); ind++)
         {
            auto curr_port = tgt_obj->get_in_port(ind);
            if(curr_port->get_id() == CLOCK_PORT_NAME || curr_port->get_id() == RESET_PORT_NAME ||
               curr_port->get_id() == START_PORT_NAME || curr_port->get_id() == STALL_PORT_NAME ||
               curr_port->get_id() == "predicate")
            {
               continue;
            }
            if(GetPointer<port_o>(curr_port)->get_is_memory() || GetPointer<port_o>(curr_port)->get_is_global() ||
               GetPointer<port_o>(curr_port)->get_is_extern())
            {
               continue;
            }
            if(num == operand)
            {
               port_tgt = curr_port;
               if(port_tgt->get_kind() == port_vector_o_K)
               {
                  port_tgt = GetPointer<port_o>(port_tgt)->get_port(port_index);
               }
               else
               {
                  THROW_ASSERT(port_index == 0, "expected 0 as port index");
               }
               break;
            }
            num++;
         }
      }
      else if(tgt_module->get_kind() == port_o_K || tgt_module->get_kind() == port_vector_o_K)
      {
         port_tgt = tgt_module;
      }
      if(!port_tgt)
      {
         tgt_module->print(std::cerr);
         THROW_ERROR("target module does not have the expected input port: " + tgt_module->get_id() + " - " +
                     tgt_module->get_path() + "\nCheck the module specification");
      }

      if(const auto hold_input = get_input_hold_input(port_tgt))
      {
         port_tgt = hold_input;
      }

      structural_type_descriptorRef port_src_type = port_src->get_typeRef();
      structural_objectRef sign = src->get_out_sign();
      if(!sign)
      {
         std::string name = "out_" + src->get_string() + "_" + src->get_structural_obj()->get_id();
         sign = SM->add_sign(name, circuit, port_src_type);
         THROW_ASSERT(port_src_type->size, "size greater than one expected");
         src->set_out_sign(sign);
         SM->add_connection(port_src, sign);
      }

      switch(i->second->get_type())
      {
         case connection_obj::DIRECT_CONN:
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "---Creating DIRECT CONNECTION");
            THROW_ASSERT(sign, "");
            THROW_ASSERT(port_tgt, tgt_module->get_path());
            auto bits_src = GET_TYPE_SIZE(sign);
            auto bits_tgt = GET_TYPE_SIZE(port_tgt);
            auto transferred_vars = i->second->get_variables();
            bool isInt = false;
            for(auto tr : transferred_vars)
            {
               auto irVar = std::get<0>(tr);
               if(irVar && irVar != INFINITE_UINT && BH->is_int(irVar))
               {
                  isInt = true;
               }
               /// same var but on different transitions, so we may stop at the first iteration
               break;
            }
            auto conn_type = structural_type_descriptor::VECTOR_BOOL;

            if(bits_src != bits_tgt)
            {
               if(port_tgt->get_typeRef()->type == structural_type_descriptor::INT || isInt)
               {
                  conn_type = structural_type_descriptor::INT;
               }
               else if(port_tgt->get_typeRef()->type == structural_type_descriptor::UINT)
               {
                  conn_type = structural_type_descriptor::UINT;
               }
               else if(port_tgt->get_typeRef()->type == structural_type_descriptor::REAL)
               {
                  conn_type = structural_type_descriptor::REAL;
               }
               else
               {
                  conn_type = structural_type_descriptor::VECTOR_BOOL;
               }
            }
            add_datapath_connection(HLS->HLS_D->get_technology_manager(), SM, sign, port_tgt, conn_type);
            break;
         }
         case connection_obj::BY_MUX:
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "---Creating MUX TREE");
            mux_allocation(HLS, SM, sign, port_tgt, i->second);
            break;
         }
         default:
            THROW_ERROR("Connection type not allowed: " + STR(i->second->get_type()));
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<-- ");
   }
}

void conn_binding::specialise_mux(const generic_objRef mux, unsigned int bits_tgt) const
{
   auto data_size = GetPointer<mux_obj>(mux)->get_bitsize();
   data_size = std::max(data_size, bits_tgt);

   structural_objectRef mux_obj = mux->get_structural_obj();
   const module_o* mux_module = GetPointer<module_o>(mux_obj);

   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "---Specializing " + mux_obj->get_path() + ": " + STR(data_size));
   /// specializing multiplexer ports
   mux_module->get_in_port(1)->type_resize(data_size);
   mux_module->get_in_port(2)->type_resize(data_size);
   mux_module->get_out_port(0)->type_resize(data_size);
}

void conn_binding::mux_allocation(const hlsRef HLS, const structural_managerRef SM, structural_objectRef src,
                                  structural_objectRef tgt, connection_objRef conn)
{
   THROW_ASSERT(src, "mux_allocation - No source object");
   THROW_ASSERT(tgt, "mux_allocation - No target object");
   unsigned long long bits_tgt = 0;
   auto transferred_vars = conn->get_variables();
   bool isInt = false;
   for(auto tr : transferred_vars)
   {
      auto irVar = std::get<0>(tr);
      if(irVar && irVar != INFINITE_UINT && BH->is_int(irVar))
      {
         isInt = true;
      }
   }
   structural_type_descriptor::s_type conn_type;
   if(tgt->get_typeRef()->type == structural_type_descriptor::INT || isInt)
   {
      bits_tgt = GET_TYPE_SIZE(tgt);
      conn_type = structural_type_descriptor::INT;
   }
   else if(tgt->get_typeRef()->type == structural_type_descriptor::UINT)
   {
      bits_tgt = GET_TYPE_SIZE(tgt);
      conn_type = structural_type_descriptor::UINT;
   }
   else if(tgt->get_typeRef()->type == structural_type_descriptor::REAL)
   {
      bits_tgt = GET_TYPE_SIZE(tgt);
      conn_type = structural_type_descriptor::REAL;
   }
   else
   {
      bits_tgt = GET_TYPE_SIZE(tgt);
      conn_type = structural_type_descriptor::VECTOR_BOOL;
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "---conn_binding::mux_allocation between " + src->get_path() + " and " + tgt->get_path());

   THROW_ASSERT(GetPointer<mux_conn>(conn), "The connection is not implemented through multiplexers");
   auto* mux_alloc = GetPointer<mux_conn>(conn);
   const std::vector<std::pair<generic_objRef, unsigned int>>& mux_tree = mux_alloc->get_mux_tree();
   THROW_ASSERT(mux_tree.size() > 0, "no mux into a mux connection");

   const structural_objectRef circuit = SM->get_circ();
   for(const auto& i : mux_tree)
   {
      auto mux_obj0 = i.first;
      auto mux = mux_obj0->get_structural_obj();
      auto in_mux = i.second;

      if(mux)
      {
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---MUX exists");
         auto* mux_object = GetPointer<module_o>(mux);

         /// adding input connection
         auto mux_input = mux_object->get_in_port(in_mux);
         THROW_ASSERT(mux_input, "classic_datapath::mux_allocation - In port does not exist");
         add_datapath_connection(HLS->HLS_D->get_technology_manager(), SM, src, mux_input, conn_type);
         return;
      }
      else
      {
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---MUX must be allocated");
         std::string name = mux_obj0->get_string();
         mux = SM->add_module_from_technology_library(name, MUX2_GATE_STD,
                                                      HLS->HLS_D->get_technology_manager()->get_library(MUX2_GATE_STD),
                                                      circuit, HLS->HLS_D->get_technology_manager());
         mux_obj0->set_structural_obj(mux);

         /// mux selector in datapath interface
         generic_objRef selector = GetPointer<mux_obj>(mux_obj0)->GetSelector();
         structural_objectRef sel_obj = selector->get_structural_obj();
         THROW_ASSERT(sel_obj, "Selector obj not created");
         /// selector in mux object
         structural_objectRef mux_sel = mux->find_member("sel", port_o_K, mux);
         THROW_ASSERT(mux_sel, "Mux selector not yet created");
         SM->add_connection(sel_obj, mux_sel);

         /// specializing allocated mux
         HLS_manager::check_bitwidth(bits_tgt);
         specialise_mux(mux_obj0, static_cast<unsigned>(bits_tgt));

         auto* mux_object = GetPointer<module_o>(mux);

         /// adding input connection
         auto mux_input = mux_object->get_in_port(in_mux);
         THROW_ASSERT(mux_input, "classic_datapath::mux_allocation - In port does not exist");
         add_datapath_connection(HLS->HLS_D->get_technology_manager(), SM, src, mux_input, conn_type);

         /// adding output signal to the multiplexer
         structural_objectRef port_out_mux = mux_object->get_out_port(0);
         THROW_ASSERT(port_out_mux, "classic_datapath::mux_allocation - Out port does not exist");
         structural_type_descriptorRef out_type = port_out_mux->get_typeRef();
         THROW_ASSERT(out_type->size, "size greater than zero expected");
         std::string sig_name = "out_" + name;
         structural_objectRef sign = SM->add_sign(sig_name, circuit, out_type);
         mux_obj0->set_out_sign(sign);
         SM->add_connection(sign, port_out_mux);
         src = sign;
      }
   }
   add_datapath_connection(HLS->HLS_D->get_technology_manager(), SM, src, tgt, conn_type);
}

void conn_binding::add_datapath_connection(const technology_managerRef TM, const structural_managerRef SM,
                                           const structural_objectRef src, const structural_objectRef tgt,
                                           unsigned int conn_type)
{
   auto bits_src = GET_TYPE_SIZE(src);
   auto bits_tgt = GET_TYPE_SIZE(tgt);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "-->Adding datapath connections " + src->get_path() + "(" + STR(bits_src) + " bits)-->" +
                      tgt->get_path() + "(" + STR(bits_tgt) + " bits)");
   // std::cerr << "adding connection between " << src->get_path() << " and " << tgt->get_path() << " conn type " <<
   // conn_type << std::endl;
   if(bits_src == bits_tgt)
   {
      THROW_ASSERT(src->get_owner(), "expected an owner for src: " + src->get_path());
      THROW_ASSERT(tgt->get_owner(), "expected an owner for tgt: " + tgt->get_path());
      if(src->get_owner() == tgt->get_owner() && src->get_kind() == port_o_K && tgt->get_kind() == port_o_K)
      {
         std::string name = "io_signal_" + src->get_id() + "_" + tgt->get_id();
         structural_type_descriptorRef sign_type = tgt->get_typeRef();
         structural_objectRef sign = SM->add_sign(name, src->get_owner(), sign_type);
         SM->add_connection(src, sign);
         SM->add_connection(sign, tgt);
      }
      else
      {
         SM->add_connection(src, tgt);
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added datapath connections (same bitsize)");
      return;
   }
   structural_objectRef circuit = SM->get_circ();
   bool is_src_int = src->get_typeRef()->type == structural_type_descriptor::INT ||
                     (conn_type == structural_type_descriptor::INT &&
                      src->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL);
   bool is_tgt_int = tgt->get_typeRef()->type == structural_type_descriptor::INT ||
                     (conn_type == structural_type_descriptor::INT &&
                      tgt->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL);
   bool is_src_real = src->get_typeRef()->type == structural_type_descriptor::REAL ||
                      (conn_type == structural_type_descriptor::REAL &&
                       src->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL);
   bool is_tgt_real = tgt->get_typeRef()->type == structural_type_descriptor::REAL ||
                      (conn_type == structural_type_descriptor::REAL &&
                       tgt->get_typeRef()->type == structural_type_descriptor::VECTOR_BOOL);

   std::string name = "conv_" + src->get_id() + (is_src_int ? "_I" : (is_src_real ? "_R" : "")) + "_" + STR(bits_src) +
                      (is_tgt_int ? "_I" : (is_tgt_real ? "_R" : "")) + "_" + STR(bits_tgt);
   if(converters.find(name) == converters.end())
   {
      // std::cerr << "name: " << name << std::endl;
      // std::cerr << src->get_typeRef()->get_name() << "--" << tgt->get_typeRef()->get_name() << std::endl;
      structural_objectRef c_obj;
      unsigned int offset = 0;
      if(!is_src_int && !is_tgt_int && !is_src_real && !is_tgt_real)
      {
         std::string library_name = TM->get_library(UUDATA_CONVERTER_STD);
         c_obj = SM->add_module_from_technology_library(name, UUDATA_CONVERTER_STD, library_name, circuit, TM);
      }
      else if(!is_src_int && !is_src_real && is_tgt_int)
      {
         std::string library_name = TM->get_library(UIDATA_CONVERTER_STD);
         c_obj = SM->add_module_from_technology_library(name, UIDATA_CONVERTER_STD, library_name, circuit, TM);
      }
      else if(is_src_int && !is_tgt_int && !is_tgt_real)
      {
         std::string library_name = TM->get_library(IUDATA_CONVERTER_STD);
         c_obj = SM->add_module_from_technology_library(name, IUDATA_CONVERTER_STD, library_name, circuit, TM);
      }
      else if(is_src_int && is_tgt_int)
      {
         std::string library_name = TM->get_library(IIDATA_CONVERTER_STD);
         c_obj = SM->add_module_from_technology_library(name, IIDATA_CONVERTER_STD, library_name, circuit, TM);
      }
      else if(is_src_real && is_tgt_real)
      {
         std::string library_name = TM->get_library(UUDATA_CONVERTER_STD);
         c_obj = SM->add_module_from_technology_library(name, UUDATA_CONVERTER_STD, library_name, circuit, TM);
      }
      else
      {
         THROW_UNREACHABLE("Conversion not expected from " + src->get_path() + "(" + src->get_typeRef()->get_name() +
                           ") to " + tgt->get_path() + "(" + tgt->get_typeRef()->get_name() + ")(" + STR(is_src_int) +
                           " " + STR(is_tgt_int) + " " + STR(is_src_real) + " " + STR(is_tgt_real) + " " +
                           STR(bits_src) + " " + STR(bits_tgt) + ")");
      }

      /// fixing input stuff
      structural_objectRef in1 = GetPointer<module_o>(c_obj)->get_in_port(offset);
      in1->type_resize(bits_src);
      SM->add_connection(src, in1);

      /// fixing output stuff
      structural_objectRef out0 = GetPointer<module_o>(c_obj)->get_out_port(0);
      out0->type_resize(bits_tgt);
      THROW_ASSERT(out0->get_typeRef()->size, "size greater than one expected");

      structural_objectRef sign = SM->add_sign("out_" + c_obj->get_id(), circuit, out0->get_typeRef());
      SM->add_connection(out0, sign);
      converters[name] = sign;
   }
   SM->add_connection(converters[name], tgt);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added datapath connections");
}

generic_objRef conn_binding::get_constant_obj(const std::string& value, const std::string& param,
                                              unsigned int precision, bool signedP)
{
   THROW_ASSERT(value != "", "value expected");
   if(constant_values.find(const_param(value, param, signedP)) == constant_values.end())
   {
      constant_values[const_param(value, param, signedP)] =
          generic_objRef(new dataport_obj("CONSTANT_" + value + (signedP ? "s" : ""), param, precision, signedP));
   }
   return constant_values[const_param(value, param, signedP)];
}

const std::map<conn_binding::const_param, generic_objRef>& conn_binding::get_constant_objs() const
{
   return constant_values;
}

void conn_binding::add_sparse_logic_dp(const hlsRef HLS, const structural_managerRef SM, const HLS_managerRef HLSMgr)
{
   const structural_objectRef circuit = SM->get_circ();
   structural_objectRef sparse_component;
   std::string resource_name, resource_instance_name;
   unsigned int resource_index = 0;
   unsigned long long bitsize = 0;
   for(const auto& component : sparse_logic)
   {
      switch(component->get_type())
      {
         case generic_obj::UU_CONV_CONN_OBJ:
         {
            resource_name = UUDATA_CONVERTER_STD;
            resource_instance_name = resource_name + "_uu_conv_sp_" + STR(resource_index);
            bitsize = GetPointer<uu_conv_conn_obj>(component)->get_bitsize();
            break;
         }
         case generic_obj::UI_CONV_CONN_OBJ:
         {
            resource_name = UIDATA_CONVERTER_STD;
            resource_instance_name = resource_name + "_ui_conv_sp_" + STR(resource_index);
            bitsize = GetPointer<ui_conv_conn_obj>(component)->get_bitsize();
            break;
         }
         case generic_obj::IU_CONV_CONN_OBJ:
         {
            resource_name = IUDATA_CONVERTER_STD;
            resource_instance_name = resource_name + "_iu_conv_sp_" + STR(resource_index);
            bitsize = GetPointer<iu_conv_conn_obj>(component)->get_bitsize();
            break;
         }
         case generic_obj::II_CONV_CONN_OBJ:
         {
            resource_name = IIDATA_CONVERTER_STD;
            resource_instance_name = resource_name + "_ii_conv_sp_" + STR(resource_index);
            bitsize = GetPointer<ii_conv_conn_obj>(component)->get_bitsize();
            break;
         }
         case generic_obj::FF_CONV_CONN_OBJ:
         {
            bitsize = GetPointer<ff_conv_conn_obj>(component)->get_bitsize_out();
            technology_nodeRef current_fu;
            resource_name = AllocationInformation::extract_bambu_provided_name(
                GetPointer<ff_conv_conn_obj>(component)->get_bitsize_in(),
                GetPointer<ff_conv_conn_obj>(component)->get_bitsize_out(), HLSMgr, current_fu);
            resource_instance_name = resource_name + "_ff_conv_sp_" + STR(resource_index);
            break;
         }
         case generic_obj::I_ASSIGN_CONN_OBJ:
         {
            resource_name = ASSIGN_SIGNED_STD;
            resource_instance_name = resource_name + "_i_assign_sp_" + STR(resource_index);
            bitsize = GetPointer<i_assign_conn_obj>(component)->get_bitsize();
            break;
         }
         case generic_obj::U_ASSIGN_CONN_OBJ:
         {
            resource_name = ASSIGN_UNSIGNED_STD;
            resource_instance_name = resource_name + "_u_assign_sp_" + STR(resource_index);
            bitsize = GetPointer<u_assign_conn_obj>(component)->get_bitsize();
            break;
         }
         case generic_obj::F_ASSIGN_CONN_OBJ:
         {
            resource_name = ASSIGN_REAL_STD;
            resource_instance_name = resource_name + "_f_assign_sp_" + STR(resource_index);
            bitsize = GetPointer<f_assign_conn_obj>(component)->get_bitsize();
            break;
         }
         default:
         {
            THROW_ERROR("sparse component not yet considered " + component->get_string());
         }
      }
      ++resource_index;
      sparse_component = SM->add_module_from_technology_library(
          resource_instance_name, resource_name, HLS->HLS_D->get_technology_manager()->get_library(resource_name),
          circuit, HLS->HLS_D->get_technology_manager());
      component->set_structural_obj(sparse_component);
      auto* sparse_module = GetPointer<module_o>(sparse_component);

      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                     "---Specializing " + sparse_component->get_path() + ": " + STR(bitsize));
      /// specializing sparse module ports
      unsigned int shift_index = 0;
      if(GetPointer<port_o>(sparse_module->get_in_port(shift_index)) &&
         GetPointer<port_o>(sparse_module->get_in_port(shift_index))->get_is_clock())
      {
         ++shift_index;
      }
      if(component->get_type() != generic_obj::FF_CONV_CONN_OBJ)
      {
         if(component->get_type() == generic_obj::FF_CONV_CONN_OBJ)
         {
            ++shift_index;
            sparse_module->get_in_port(shift_index)
                ->type_resize(GetPointer<ff_conv_conn_obj>(component)->get_bitsize_in());
         }
         else
         {
            sparse_module->get_in_port(shift_index)->type_resize(bitsize);
         }
      }
      if(component->get_type() != generic_obj::UU_CONV_CONN_OBJ &&
         component->get_type() != generic_obj::UI_CONV_CONN_OBJ &&
         component->get_type() != generic_obj::IU_CONV_CONN_OBJ &&
         component->get_type() != generic_obj::II_CONV_CONN_OBJ &&
         component->get_type() != generic_obj::FF_CONV_CONN_OBJ &&
         component->get_type() != generic_obj::I_ASSIGN_CONN_OBJ &&
         component->get_type() != generic_obj::U_ASSIGN_CONN_OBJ &&
         component->get_type() != generic_obj::F_ASSIGN_CONN_OBJ)
      {
         sparse_module->get_in_port(shift_index + 1)->type_resize(bitsize);
      }
      if(component->get_type() != generic_obj::FF_CONV_CONN_OBJ)
      {
         sparse_module->get_out_port(0)->type_resize(bitsize);
      }
   }
}

void conn_binding::print() const
{
   for(const auto& conn : conn_implementation)
   {
      generic_objRef src = std::get<0>(conn.first);
      generic_objRef tgt = std::get<1>(conn.first);
      auto op = std::get<2>(conn.first);
      std::string str = conn.second->get_string();
      if(conn.second->get_type() == connection_obj::BY_MUX)
      {
         str = "MUX_TREE [" + STR(GetPointer<mux_conn>(conn.second)->get_mux_tree_size()) + "] => " + str;
      }
      INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level,
                     "---Source: " + src->get_string() + " Target: " + tgt->get_string() + "(" + STR(op) + ") " +
                         " connected by: " + str);
   }
}

unsigned long long conn_binding::determine_bit_level_mux() const
{
   CustomOrderedSet<generic_objRef> mux;
   for(const auto& it : conn_implementation)
   {
      if(!GetPointer<mux_conn>(it.second))
      {
         continue;
      }
      const std::vector<std::pair<generic_objRef, unsigned int>>& tree =
          GetPointer<mux_conn>(it.second)->get_mux_tree();
      for(const auto& v : tree)
      {
         mux.insert(v.first);
      }
   }
   auto bit_mux = 0ull;
   for(const auto& m : mux)
   {
      bit_mux += GetPointer<mux_obj>(m)->get_bitsize();
   }
   return bit_mux;
}

void conn_binding::add_command_ports(const HLS_managerRef HLSMgr, const hlsRef HLS, const structural_managerRef SM)
{
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding command ports");
   auto circuit = SM->get_circ();
   const auto TM = HLS->HLS_D->get_technology_manager();

   const auto FB = HLSMgr->CGetFunctionBehavior(HLS->functionId);
   const auto data = FB->GetOpGraph(FunctionBehavior::DFG);

   /// define the type for boolean command signals
   structural_type_descriptorRef boolean_port_type(new structural_type_descriptor("bool", 0));
   std::map<gc_vertex_descriptor, structural_objectRef> skip_done_signals;
   std::map<gc_vertex_descriptor, structural_objectRef> effective_done_signals;
   std::map<structural_objectRef, structural_objectRef> sig;

   const auto add_bool_signal = [&](const std::string& base_name) {
      return SM->add_sign(base_name + "_" + STR(unique_id++), circuit, boolean_port_type);
   };

   const auto get_raw_done_signal = [&](const gc_vertex_descriptor op) -> structural_objectRef {
      auto fu_unit = HLS->Rfu->get(op);
      auto fu_obj = fu_unit->get_structural_obj();
      auto done = fu_obj->find_member(DONE_PORT_NAME, port_o_K, fu_obj);
      if(!done)
      {
         return {};
      }
      std::string sign_owner_id = done->get_owner()->get_id();
      if(done->get_kind() == port_vector_o_K)
      {
         THROW_ASSERT(GetPointer<port_o>(done)->get_ports_size() != 0,
                      "port not correctly initialized" + done->get_path());
         THROW_ASSERT(GetPointer<funit_obj>(fu_unit), "unexpected port configuration");
         done = GetPointer<port_o>(done)->get_port(GetPointer<funit_obj>(fu_unit)->get_index() %
                                                   GetPointer<port_o>(done)->get_ports_size());
         THROW_ASSERT(done, "Missing done_port from function call " + fu_unit->get_string());
         sign_owner_id = sign_owner_id + "_P" + done->get_id();
      }
      if(sig.find(done) == sig.end())
      {
         sig[done] = SM->add_sign("s_done_" + sign_owner_id, SM->get_circ(), boolean_port_type);
         SM->add_connection(sig[done], done);
      }
      return sig[done];
   };

   const auto get_effective_done_signal = [&](const gc_vertex_descriptor op) -> structural_objectRef {
      const auto done_it = effective_done_signals.find(op);
      if(done_it != effective_done_signals.end())
      {
         return done_it->second;
      }

      const auto raw_done = get_raw_done_signal(op);
      if(!raw_done)
      {
         return {};
      }

      const auto skip_it = skip_done_signals.find(op);
      if(skip_it == skip_done_signals.end())
      {
         effective_done_signals[op] = raw_done;
         return raw_done;
      }

      const auto op_name = data.CGetNodeInfo(op).vertex_name;
      const auto or_gate =
          SM->add_module_from_technology_library("predicated_done_or_" + op_name + "_" + STR(unique_id), OR_GATE_STD,
                                                 TM->get_library(OR_GATE_STD), circuit, TM);
      const auto done_signal = add_bool_signal("s_predicated_done_" + op_name);
      SM->add_connection(done_signal, or_gate->find_member("out1", port_o_K, or_gate));
      const auto inputs = or_gate->find_member("in", port_vector_o_K, or_gate);
      auto* done_or_inputs = GetPointer<port_o>(inputs);
      done_or_inputs->add_n_ports(2U, inputs);
      SM->add_connection(done_or_inputs->get_port(0), raw_done);
      SM->add_connection(done_or_inputs->get_port(1), skip_it->second);
      effective_done_signals[op] = done_signal;
      return done_signal;
   };

   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding starting ports");
   // HLS->operations is an unordered set of vertex descriptors (pointers): visit the operations by IR node id, since
   // the names of the gates and signals added below take their unique_id in this order.
   std::vector<gc_vertex_descriptor> operations(HLS->operations.begin(), HLS->operations.end());
   std::sort(operations.begin(), operations.end(), [&](const gc_vertex_descriptor lhs, const gc_vertex_descriptor rhs) {
      return data.CGetNodeInfo(lhs).GetNodeId() < data.CGetNodeInfo(rhs).GetNodeId();
   });
   for(auto j : operations)
   {
      auto tn = HLS->allocation_information->get_fu(HLS->Rfu->get_assign(j));
      auto op_tn = GetPointer<functional_unit>(tn)->get_operation(
          ir_helper::NormalizeTypename(data.CGetNodeInfo(j).GetOperation()));
      THROW_ASSERT(GetPointer<operation>(op_tn)->time_m,
                   "Time model not available for operation: " + data.CGetNodeInfo(j).vertex_name);
      /// check for start port
      auto CM = GetPointer<functional_unit>(tn)->CM;
      if(!CM)
      {
         continue;
      }
      structural_objectRef top = CM->get_circ();
      THROW_ASSERT(top, "expected");
      auto* fu_module = GetPointer<module_o>(top);
      THROW_ASSERT(fu_module, "expected");
      structural_objectRef start_port_i = fu_module->find_member(START_PORT_NAME, port_o_K, top);
      if(((data.CGetNodeInfo(j).node_type & TYPE_EXTERNAL) && start_port_i) ||
         !GetPointer<operation>(op_tn)->is_bounded() || start_port_i)
      {
         bind_selector_port(conn_binding::IN, commandport_obj::UNBOUNDED, j, data);
         bind_selector_port(conn_binding::OUT, commandport_obj::UNBOUNDED, j, data);
      }
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added starting ports");

   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding inputs");
   std::map<structural_objectRef, std::list<structural_objectRef>, structural_object_path_less> calls;
   std::map<structural_objectRef, std::list<gc_vertex_descriptor>> start_to_vertex;
   std::map<gc_vertex_descriptor, structural_objectRef> vertex_to_selector;
   if(selectors.find(conn_binding::IN) != selectors.end())
   {
      auto connection_binding_sets = selectors.find(conn_binding::IN)->second;
      for(auto j = connection_binding_sets.begin(); j != connection_binding_sets.end(); ++j)
      {
         // unit associate with selector
         const generic_objRef elem = j->first.first;
         // operation's index
         auto oper = j->first.second;
         /// if elem is a functional unit and has more than one operation, add a selector for each operation (e.g.
         /// selector_LOAD_1...)
         switch(elem->get_type())
         {
            case generic_obj::FUNCTIONAL_UNIT:
            {
               auto type_fu = GetPointer<funit_obj>(elem)->get_fu();
               auto tmp_ops_node =
                   GetPointer<functional_unit>(HLS->allocation_information->get_fu(type_fu))->get_operations();
               THROW_ASSERT(GetPointer<commandport_obj>(j->second), "Not valid command port");
               auto sel_obj = SM->add_port("fuselector_" + elem->get_string() + "_" + tmp_ops_node[oper]->get_name(),
                                           port_o::IN, circuit, boolean_port_type);
               (j->second)->set_structural_obj(sel_obj);
               auto fu_mod = elem->get_structural_obj();
               THROW_ASSERT(fu_mod, "not correct module");
               auto port_selector = fu_mod->find_member("sel_" + tmp_ops_node[oper]->get_name(), port_o_K, fu_mod);
               /// no port selector means that functional units can implement different operations without using a
               /// selector (i.e., it has several alias operation)
               if(port_selector)
               {
                  if(port_selector->get_kind() == port_vector_o_K)
                  {
                     THROW_ASSERT(GetPointer<port_o>(port_selector)->get_ports_size() != 0,
                                  "port not correctly initialized" + port_selector->get_path());
                     port_selector = GetPointer<port_o>(port_selector)
                                         ->get_port(GetPointer<funit_obj>(elem)->get_index() %
                                                    GetPointer<port_o>(port_selector)->get_ports_size());
                  }
                  const auto hold_input = get_input_hold_input(port_selector);
                  SM->add_connection(hold_input ? hold_input : port_selector, sel_obj);
               }
               break;
            }
            case generic_obj::REGISTER:
            {
               auto reg_mod = elem->get_structural_obj();

               THROW_ASSERT(GetPointer<commandport_obj>(j->second), "Not valid command port");
               auto sel_obj = SM->add_port("wrenable_" + reg_mod->get_id(), port_o::IN, circuit, boolean_port_type);
               (j->second)->set_structural_obj(sel_obj);

               auto port_wenable = reg_mod->find_member(WENABLE_PORT_NAME, port_o_K, reg_mod);
               SM->add_connection(port_wenable, sel_obj);
               break;
            }
            case generic_obj::MULTI_UNBOUNDED_OBJ:
            {
               auto mu_mod = elem->get_structural_obj();

               THROW_ASSERT(GetPointer<commandport_obj>(j->second), "Not valid command port");
               auto sel_obj = SM->add_port("muenable_" + mu_mod->get_id(), port_o::IN, circuit, boolean_port_type);
               (j->second)->set_structural_obj(sel_obj);

               auto port_enable = mu_mod->find_member("enable", port_o_K, mu_mod);
               SM->add_connection(port_enable, sel_obj);
               break;
            }
            case generic_obj::COMMAND_PORT:
            case generic_obj::CONNECTION_ELEMENT:
            {
               THROW_ASSERT(GetPointer<commandport_obj>(j->second), "Not valid command port");
               const auto selector_name = "selector_" + elem->get_string() + (oper == 0 ? "" : "_" + STR(oper));
               THROW_ASSERT(!structural_manager::check_object(selector_name, circuit, port_o_K),
                            "Duplicate selector port " + selector_name);
               INDENT_DBG_MEX(DEBUG_LEVEL_PEDANTIC, debug_level,
                              "---Adding selector_" + elem->get_string() + " " + STR(elem->get_type()));
               auto sel_obj = SM->add_port(selector_name, port_o::IN, circuit, boolean_port_type);
               (j->second)->set_structural_obj(sel_obj);

               if(GetPointer<commandport_obj>(j->second)->get_command_type() == commandport_obj::UNBOUNDED)
               {
                  auto op = GetPointer<commandport_obj>(j->second)->get_vertex();
                  const auto op_name = data.CGetNodeInfo(op).vertex_name;
                  vertex_to_selector[op] = sel_obj;
                  const auto predicate_port = get_command_predicate(op);
                  auto fu_unit = HLS->Rfu->get(op);
                  auto fu_obj = fu_unit->get_structural_obj();
                  const auto native_predicate = fu_obj->find_member("predicate", port_o_K, fu_obj);
                  structural_objectRef start_signal = sel_obj;
                  const auto op_node = HLSMgr->get_ir_manager()->GetIRNode(data.CGetNodeInfo(op).GetNodeId());
                  const auto call_predicate = getCallPredicate(op_node);
                  THROW_ASSERT(!(call_predicate && call_predicate->get_kind() == constant_int_val_node_K &&
                                 ir_helper::GetConstValue(call_predicate) == 0),
                               "DCE did not remove a call with constant-false predicate: " + STR(op_node));
                  if(predicate_port)
                  {
                     const auto predicate_gate = SM->add_module_from_technology_library(
                         "predicate_buf_" + op_name + "_" + STR(unique_id), ASSIGN_GATE_STD, LIBRARY_STD, circuit, TM);
                     const auto predicate_in = predicate_gate->find_member("in1", port_o_K, predicate_gate);
                     const auto predicate_out = predicate_gate->find_member("out1", port_o_K, predicate_gate);
                     predicate_in->type_resize(1U);
                     predicate_out->type_resize(1U);
                     const auto predicate_signal = add_bool_signal("s_predicate_" + op_name);
                     predicate_port->set_structural_obj(predicate_in);
                     predicate_port->set_out_sign(predicate_signal);
                     SM->add_connection(predicate_signal, predicate_out);

                     const auto start_and = SM->add_module_from_technology_library(
                         "predicated_start_and_" + op_name + "_" + STR(unique_id), AND_GATE_STD,
                         TM->get_library(AND_GATE_STD), circuit, TM);
                     const auto start_inputs = start_and->find_member("in", port_o_K, start_and);
                     auto* start_ports = GetPointer<port_o>(start_inputs);
                     start_ports->add_n_ports(2U, start_inputs);
                     start_signal = add_bool_signal("s_start_eff_" + op_name);
                     SM->add_connection(start_signal, start_and->find_member("out1", port_o_K, start_and));
                     SM->add_connection(start_ports->get_port(0), sel_obj);
                     SM->add_connection(start_ports->get_port(1), predicate_signal);

                     if(!native_predicate)
                     {
                        const auto predicate_not = SM->add_module_from_technology_library(
                            "predicate_not_" + op_name + "_" + STR(unique_id), NOT_GATE_STD, LIBRARY_STD, circuit, TM);
                        const auto not_input = predicate_not->find_member("in1", port_o_K, predicate_not);
                        const auto not_signal = add_bool_signal("s_not_predicate_" + op_name);
                        SM->add_connection(not_input, predicate_signal);
                        SM->add_connection(not_signal, predicate_not->find_member("out1", port_o_K, predicate_not));

                        const auto skip_and = SM->add_module_from_technology_library(
                            "skip_done_and_" + op_name + "_" + STR(unique_id), AND_GATE_STD, TM->get_library(AND_GATE_STD),
                            circuit, TM);
                        const auto skip_inputs = skip_and->find_member("in", port_o_K, skip_and);
                        auto* skip_ports = GetPointer<port_o>(skip_inputs);
                        skip_ports->add_n_ports(2U, skip_inputs);
                        const auto skip_signal = add_bool_signal("s_skip_done_" + op_name);
                        SM->add_connection(skip_signal, skip_and->find_member("out1", port_o_K, skip_and));
                        SM->add_connection(skip_ports->get_port(0), sel_obj);
                        SM->add_connection(skip_ports->get_port(1), not_signal);
                        skip_done_signals[op] = skip_signal;
                     }
                  }
                  if(native_predicate)
                  {
                     // A shared FU must receive the predicate of the operation started this cycle.
                     // OR the qualified predicates, but deliver the unqualified starts separately:
                     // the FU itself completes skipped operations without synchronization effects.
                     calls[native_predicate].push_back(start_signal);
                     start_to_vertex[native_predicate].push_back(op);
                     start_signal = sel_obj;
                  }
                  auto start = fu_obj->find_member(START_PORT_NAME, port_o_K, fu_obj);
                  THROW_ASSERT(start, fu_obj->get_path());
                  calls[start].push_back(start_signal);
                  start_to_vertex[start].push_back(op);
               }
               break;
            }
            default:
            {
               THROW_ERROR("Not supported generic_obj " + STR(elem->get_type()));
            }
         }
      }
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added inputs");
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding calls connections");
   for(auto& call : calls)
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding connections of " + call.first->get_path());
      const auto isMultipleModule = GetPointer<module_o>(call.first->get_owner()) &&
                                    GetPointer<module_o>(call.first->get_owner())->get_multi_unit_multiplicity();
      if(call.second.size() == 1 && !isMultipleModule)
      {
         SM->add_connection(call.first, call.second.front());
      }
      else
      {
         if(isMultipleModule)
         {
            THROW_ASSERT(start_to_vertex.find(call.first) != start_to_vertex.end(), "unexpected condition");
            THROW_ASSERT(call.first->get_kind() == port_vector_o_K, "unexpected condition");
            std::map<structural_objectRef, std::list<structural_objectRef>, structural_object_path_less> toOred;
            auto ports_it = call.second.begin();
            for(auto v : start_to_vertex.at(call.first))
            {
               const auto tn = HLS->allocation_information->get_fu(HLS->Rfu->get_assign(v));
               const auto index = HLS->Rfu->get_index(v);
#if HAVE_ASSERTS
               const auto multiplicity = GetPointer<module_o>(call.first->get_owner())->get_multi_unit_multiplicity();
#endif
               THROW_ASSERT(multiplicity == GetPointer<port_o>(call.first)->get_ports_size(), "unexpected condition");
               THROW_ASSERT(index < multiplicity,
                            "unexpected condition: index: " + STR(index) + ", multiplicity: " + STR(multiplicity));
               auto sp_i = GetPointer<port_o>(call.first)->get_port(index);
               toOred[sp_i].push_back(*ports_it);

               THROW_ASSERT(ports_it != call.second.end(), "unexpected condition");
               ++ports_it;
            }
            for(const auto& pp_pair : toOred)
            {
               if(pp_pair.second.size() == 1)
               {
                  SM->add_connection(pp_pair.first, pp_pair.second.front());
               }
               else
               {
                  const auto library = TM->get_library(OR_GATE_STD);
                  const auto or_gate = SM->add_module_from_technology_library(
                      "or_" + pp_pair.first->get_owner()->get_id() + STR(unique_id), OR_GATE_STD, library,
                      SM->get_circ(), TM);
                  const auto start_or_signal = SM->add_sign(
                      "s_" + pp_pair.first->get_owner()->get_id() + STR(unique_id), SM->get_circ(), boolean_port_type);
                  ++unique_id;
                  SM->add_connection(start_or_signal, or_gate->find_member("out1", port_o_K, or_gate));
                  SM->add_connection(start_or_signal, pp_pair.first);
                  const auto in = or_gate->find_member("in", port_vector_o_K, or_gate);
                  auto port = GetPointer<port_o>(in);
                  port->add_n_ports(static_cast<unsigned int>(pp_pair.second.size()), in);
                  unsigned int num = 0;
                  for(auto a = pp_pair.second.begin(); a != pp_pair.second.end(); ++a, ++num)
                  {
                     SM->add_connection(*a, port->get_port(num));
                  }
               }
            }
         }
         else
         {
            const auto library = TM->get_library(OR_GATE_STD);
            const auto or_gate = SM->add_module_from_technology_library(
                "or_" + call.first->get_owner()->get_id() + STR(unique_id), OR_GATE_STD, library, SM->get_circ(), TM);
            const auto start_or_signal = SM->add_sign("s_" + call.first->get_owner()->get_id() + STR(unique_id),
                                                      SM->get_circ(), boolean_port_type);
            ++unique_id;
            SM->add_connection(start_or_signal, or_gate->find_member("out1", port_o_K, or_gate));
            SM->add_connection(start_or_signal, call.first);
            const auto in = or_gate->find_member("in", port_vector_o_K, or_gate);
            auto port = GetPointer<port_o>(in);
            port->add_n_ports(static_cast<unsigned int>(call.second.size()), in);
            unsigned int num = 0;
            for(auto a = call.second.begin(); a != call.second.end(); ++a, ++num)
            {
               SM->add_connection(*a, port->get_port(num));
            }
         }
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added connections of " + call.first->get_path());
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added calls connections");
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding multi-unbounded controllers connections");
   for(const auto& state2mu : HLS->fsm_info->getMuCtrls())
   {
      auto mu = state2mu.second;
      auto mu_mod = mu->get_structural_obj();
      auto mut = GetPointer<multi_unbounded_obj>(mu);
      const auto& ops = mut->get_ops();
      std::vector<std::pair<gc_vertex_descriptor, structural_objectRef>> ordered_ops;
      ordered_ops.reserve(ops.size());
      for(const auto& op : ops)
      {
         const auto done_signal = get_effective_done_signal(op);
         THROW_ASSERT(done_signal, "Missing done_port from function call " + HLS->Rfu->get(op)->get_string());
         ordered_ops.emplace_back(op, done_signal);
      }
      std::sort(ordered_ops.begin(), ordered_ops.end(),
                [](const auto& lhs, const auto& rhs) { return lhs.second->get_id() < rhs.second->get_id(); });
      auto inOps = mu_mod->find_member("ops", port_vector_o_K, mu_mod);
      auto* port = GetPointer<port_o>(inOps);
      auto j = 0u;
      for(const auto& [op, done_signal] : ordered_ops)
      {
         THROW_ASSERT(port->get_port(j), "port->get_port(j) not found");
         const auto& port_obj = port->get_port(j);
         SM->add_connection(port_obj, done_signal);
         ++j;
      }
      auto Starts = mu_mod->find_member("starts", port_vector_o_K, mu_mod);
      if(Starts)
      {
         j = 0u;
         auto* sport = GetPointer<port_o>(Starts);
         for(const auto& [op, _] : ordered_ops)
         {
            THROW_ASSERT(vertex_to_selector.find(op) != vertex_to_selector.end(), "unexpected condition");
            auto inSelector = vertex_to_selector.at(op);
            THROW_ASSERT(sport->get_port(j), "sport->get_port(j) not found");
            const auto& sport_obj = sport->get_port(j);
            SM->add_connection(sport_obj, inSelector);
            ++j;
         }
      }
      HLS->Rconn->bind_selector_port(conn_binding::OUT, commandport_obj::MULTI_UNBOUNDED, mu, 0);
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added multi-unbounded controllers connections");

   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Adding outputs");
   /// output signals to the controller for condition evaluation
   if(selectors.find(conn_binding::OUT) != selectors.end())
   {
      auto connection_binding_sets = selectors.find(conn_binding::OUT)->second;
      for(auto j = connection_binding_sets.begin(); j != connection_binding_sets.end(); ++j)
      {
         THROW_ASSERT(GetPointer<commandport_obj>(j->second), "Not valid command port");
         if(GetPointer<commandport_obj>(j->second)->get_command_type() == commandport_obj::MULTIIF)
         {
            auto op = GetPointer<commandport_obj>(j->second)->get_vertex();
            std::vector<HLS_manager::io_binding_type> var_read = HLSMgr->get_required_values(HLS->functionId, op);
            auto vect_size = static_cast<unsigned int>(var_read.size());
            structural_type_descriptorRef multiif_port_type(new structural_type_descriptor("bool", vect_size));
            auto sel_obj = SM->add_port(GetPointer<commandport_obj>(j->second)->get_string(), port_o::OUT, circuit,
                                        multiif_port_type);
            (j->second)->set_structural_obj(sel_obj);
         }
         else if(GetPointer<commandport_obj>(j->second)->get_command_type() == commandport_obj::MULTI_UNBOUNDED)
         {
            auto mu_mod = j->second->get_structural_obj();
            auto mu_obj = j->first.first;
            auto alldone_command_port = SM->add_port(GetPointer<commandport_obj>(j->second)->get_string(), port_o::OUT,
                                                     circuit, boolean_port_type);
            THROW_ASSERT(GetPointer<multi_unbounded_obj>(mu_obj), "unexpected condition");
            SM->add_connection(GetPointer<multi_unbounded_obj>(mu_obj)->get_out_sign(), alldone_command_port);
            (j->second)->set_structural_obj(alldone_command_port);
         }
         else
         {
            auto sel_obj = SM->add_port(GetPointer<commandport_obj>(j->second)->get_string(), port_o::OUT, circuit,
                                        boolean_port_type);
            (j->second)->set_structural_obj(sel_obj);

            if(GetPointer<commandport_obj>(j->second)->get_command_type() == commandport_obj::UNBOUNDED)
            {
               auto op = GetPointer<commandport_obj>(j->second)->get_vertex();
               const auto done_signal = get_effective_done_signal(op);
               if(done_signal)
               {
                  SM->add_connection(done_signal, sel_obj);
               }
            }
         }
      }
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added outputs");

   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Added command ports");
}

void conn_binding::cleanInternals()
{
   command_input_ports.clear();
   command_output_ports.clear();
   conn_variables.clear();
}

conn_binding::ConnectionTarget::ConnectionTarget(generic_objRef tgt, unsigned int tgt_port, unsigned int tgt_port_index)
    : std::tuple<generic_objRef, unsigned int, unsigned int>(std::make_tuple(tgt, tgt_port, tgt_port_index))
{
}

bool conn_binding::ConnectionTarget::operator<(const ConnectionTarget& other) const
{
   /// Note we compare by using refcount; if they are different, we use name to sort, assuming that they are different
   if((std::get<0>(*this)) != (std::get<0>(other)))
   {
      THROW_ASSERT(std::get<0>(*this)->get_string() != std::get<0>(other)->get_string(),
                   "Found generic object with same name " + std::get<0>(*this)->get_string());
      return std::get<0>(*this)->get_string() < std::get<0>(other)->get_string();
   }
   if(std::get<1>(*this) != std::get<1>(other))
   {
      return std::get<1>(*this) < std::get<1>(other);
   }
   if(std::get<2>(*this) != std::get<2>(other))
   {
      return std::get<2>(*this) < std::get<2>(other);
   }
   return false;
}

bool conn_binding::ConnectionSorter::operator()(const connection& x, const connection& y) const
{
   if(*(std::get<0>(x)) < *(std::get<0>(y)))
   {
      return true;
   }
   if(*(std::get<0>(y)) < *(std::get<0>(x)))
   {
      return false;
   }
   if(*(std::get<1>(x)) < *(std::get<1>(y)))
   {
      return true;
   }
   if(*(std::get<1>(y)) < *(std::get<1>(x)))
   {
      return false;
   }
   if(std::get<2>(x) < std::get<2>(y))
   {
      return true;
   }
   if(std::get<2>(y) < std::get<2>(x))
   {
      return false;
   }
   if(std::get<3>(x) < std::get<3>(y))
   {
      return true;
   }
   if(std::get<3>(y) < std::get<3>(x))
   {
      return false;
   }
   return false;
}
