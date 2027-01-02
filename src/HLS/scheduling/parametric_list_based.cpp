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
 * @file parametric_list_based.cpp
 * @brief Class implementation of the parametric_list_based structure.
 *
 * This file implements some of the parametric_list_based member functions.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 * @author Marco Lattuada <lattuada@elet.polimi.it>
 *
 */
#include "parametric_list_based.hpp"

#include "ASLAP.hpp"
#include "DAG_SSSP.hpp"
#include "FSMInfo.hpp"
#include "Parameter.hpp"
#include "allocation.hpp"
#include "allocation_information.hpp"
#include "basic_block.hpp"
#include "behavioral_helper.hpp"
#include "call_graph.hpp"
#include "call_graph_manager.hpp"
#include "cpu_time.hpp"
#include "design_flow_graph.hpp"
#include "design_flow_manager.hpp"
#include "exceptions.hpp"
#include "fileIO.hpp"
#include "fu_binding.hpp"
#include "function_behavior.hpp"
#include "function_frontend_flow_step.hpp"
#include "functions.hpp"
#include "hls.hpp"
#include "hls_constraints.hpp"
#include "ir_basic_block.hpp"
#include "ir_helper.hpp"
#include "ir_manager.hpp"
#include "ir_node.hpp"
#include "loop.hpp"
#include "loops.hpp"
#include "memory.hpp"
#include "schedule.hpp"
#include "string_manipulation.hpp"
#include "structural_manager.hpp"
#include "structural_objects.hpp"
#include "technology_manager.hpp"
#include "technology_node.hpp"
#include "utility.hpp"
#include "xml_document.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <utility>

PrioritySorter::PrioritySorter(refcount<priority_data<int>> _priority, const OpGraph& _op_graph)
    : priority(std::move(_priority)), op_graph(_op_graph)
{
}

bool PrioritySorter::operator()(OpGraph::vertex_descriptor x, OpGraph::vertex_descriptor y) const
{
   const auto x_priority = priority->operator()(x);
   const auto y_priority = priority->operator()(y);
   if(x_priority != y_priority)
   {
      return x_priority > y_priority;
   }
   return op_graph.CGetNodeInfo(x).vertex_name < op_graph.CGetNodeInfo(y).vertex_name;
}

/**
 * Functor used to compare two vertices with respect to an order based on the control steps associated with the
 * vertices.
 */
struct cs_ordering_functor
{
 private:
   /// copy of the order: control step associated with the vertices.
   const OpVertexMap<double>& order;
   const OpGraph& op_graph;

 public:
   /**
    * functor function used to compare two vertices with respect to the control step associated with the vertices.
    * @param a is the first vertex
    * @param b is the second vertex
    * @return true when order(a) < order(b)
    */
   bool operator()(OpGraph::vertex_descriptor a, OpGraph::vertex_descriptor b) const
   {
      return order.at(a) < order.at(b) || (order.at(a) == order.at(b) &&
                                           op_graph.CGetNodeInfo(a).vertex_name < op_graph.CGetNodeInfo(b).vertex_name);
   }

   /**
    * Constructor
    * @param o is the order.
    * @param opGraph is the operation graph.
    */
   cs_ordering_functor(const OpVertexMap<double>& o, const OpGraph& opGraph) : order(o), op_graph(opGraph)
   {
   }
};

/**
 * Functor used to compare which of two resources has to be considered first in the scheduling
 */
struct resource_ordering_functor
{
 private:
   /// copy of the order: control step associated with the vertices.
   const AllocationInformationConstRef all;

 public:
   resource_ordering_functor(AllocationInformationConstRef _all) : all(std::move(_all))
   {
   }

   /**
    * functor function used to compare two resources with respect to their performances
    * @param a is the first resource
    * @param b is the second resource
    * @return true when a is faster than b
    */
   bool operator()(const unsigned int& a, const unsigned int& b) const
   {
      std::string prefix(PROXY_PREFIX);
      std::string aFunName = all->get_fu_name(a).first + STR(a);
      std::string bFunName = all->get_fu_name(b).first + STR(b);
      if(aFunName.find(prefix) != std::string::npos)
      {
         aFunName = aFunName.substr(prefix.length());
      }
      if(bFunName.find(prefix) != std::string::npos)
      {
         bFunName = bFunName.substr(prefix.length());
      }

      unsigned char wm_a = all->is_indirect_access_memory_unit(a) ? 1 : 0;
      unsigned char wm_b = all->is_indirect_access_memory_unit(b) ? 1 : 0;
      double we_a = all->get_worst_execution_time(a);
      double we_b = all->get_worst_execution_time(b);
      double wa_a = all->get_area(a);
      double wa_b = all->get_area(b);
      return ((wm_a > wm_b) || (wm_a == wm_b && we_a < we_b) || (wm_a == wm_b && we_a == we_b && wa_a < wa_b) ||
              (wm_a == wm_b && we_a == we_b && wa_a == wa_b && aFunName < bFunName));
   }
};

/**
 * Functor to sort vertex by node name
 */
class compare_vertex_by_name
{
   const OpGraph& op_graph;

 public:
   /**
    * Constructor.
    *
    * @param _G is the operation graph.
    */
   explicit compare_vertex_by_name(const OpGraph& _G) : op_graph(_G)
   {
   }

   bool operator()(OpGraph::vertex_descriptor a, OpGraph::vertex_descriptor b) const
   {
      return op_graph.CGetNodeInfo(a).vertex_name < op_graph.CGetNodeInfo(b).vertex_name;
   }
};

/**
 * The key comparison function for edge-integer set based on levels
 */
class edge_integer_order_by_map
{
 private:
   /// Topological sorted vertices
   const std::map<OpGraph::vertex_descriptor, unsigned int>& ref;

/// Graph
#if HAVE_ASSERTS
   const OpGraph* g;
#endif

 public:
   /**
    * Constructor
    * @param _ref is the map with the topological sort of vertices
    * @param _g is a graph used only for debugging purposes to print vertex names
    */
   edge_integer_order_by_map(const std::map<OpGraph::vertex_descriptor, unsigned int>& _ref, const OpGraph* _g
#if HAVE_ASSERTS
                             )
       : ref(_ref), g(_g)
#else
                             )
       : ref(_ref)
#endif
   {
#if !HAVE_ASSERTS
      static_cast<void>(_g);
#endif
   }

   /**
    * Compare position of two vertices in topological sorted
    * @param x is the first pair of vertex
    * @param y is the second pair of vertex
    * @return true if x precedes y in topological sort, false otherwise
    */
   bool
   operator()(const std::pair<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>, unsigned int>& x,
              const std::pair<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>, unsigned int>& y) const
   {
      THROW_ASSERT(ref.find(x.first.first) != ref.end(),
                   "Vertex " + g->CGetNodeInfo(x.first.first).vertex_name + " is not in topological_sort");
      THROW_ASSERT(ref.find(y.first.first) != ref.end(),
                   "Vertex " + g->CGetNodeInfo(y.first.first).vertex_name + " is not in topological_sort");
      THROW_ASSERT(ref.find(x.first.second) != ref.end(),
                   "Vertex " + g->CGetNodeInfo(x.first.second).vertex_name + " is not in topological_sort");
      THROW_ASSERT(ref.find(y.first.second) != ref.end(),
                   "Vertex " + g->CGetNodeInfo(y.first.second).vertex_name + " is not in topological_sort");
      if(ref.find(x.first.first)->second != ref.find(y.first.first)->second)
      {
         return ref.find(x.first.first)->second < ref.find(y.first.first)->second;
      }
      else if(ref.find(x.first.second)->second != ref.find(y.first.second)->second)
      {
         return ref.find(x.first.second)->second < ref.find(y.first.second)->second;
      }
      else
      {
         return x.second < y.second;
      }
   }
};

/// The name of the unit for the messages: a proxy has the name of the function it stands for
static std::string get_called_name(const hlsRef HLS, unsigned int fu_type)
{
   const auto [fu_name, library] = HLS->allocation_information->get_fu_name(fu_type);
   if(library == PROXY_LIBRARY)
   {
      for(const std::string prefix : {WRAPPED_PROXY_PREFIX, PROXY_PREFIX})
      {
         if(starts_with(fu_name, prefix))
         {
            return fu_name.substr(prefix.size());
         }
      }
   }
   return fu_name;
}

/// In a pipelined loop, a pipelined operation is live only while it is in its initiation window. With
/// skip_held_windows it is not live even then when it is bounded with an initiation time above 1:
/// mux_connection_binding gives that unit an INPUT_HOLD on every input, which keeps the operands of the operation for
/// the whole window, so the stage may end during the window. The start of an unbounded operation still waits for the
/// end of the window.
/// The window is counted in control steps: a starting time divided by the clock period can fall just below the step
/// (12 * 5.6 / 5.6 < 12).
static bool
check_if_is_live_in_next_cycle(const std::set<OpGraph::vertex_descriptor, cs_ordering_functor>& live_vertices,
                               const unsigned int current_cycle, const Schedule& schedule,
                               const OpVertexMap<double>& ending_time, double clock_cycle, bool LPBB_predicate,
                               const OpGraph& flow_graph, hlsRef HLS, bool skip_held_windows)
{
   auto live_vertex_it = live_vertices.begin();
   while(live_vertex_it != live_vertices.end())
   {
      bool considerVertex = true;
      if(LPBB_predicate)
      {
         const auto fu_type = HLS->Rfu->get_assign(*live_vertex_it);
         const auto II = HLS->allocation_information->get_initiation_time(fu_type, *live_vertex_it);
         const auto inputs_held =
             skip_held_windows && II > 1u &&
             HLS->allocation_information->is_operation_bounded(flow_graph, *live_vertex_it, fu_type);
         if(II == 0u || (!inputs_held && (current_cycle + 1) < (II + schedule.get_cstep(*live_vertex_it).second)))
         {
            considerVertex = true;
         }
         else
         {
            considerVertex = false;
         }
      }
      else
      {
         considerVertex = true;
      }

      if(considerVertex && ending_time.find(*live_vertex_it)->second > double(current_cycle + 1) * clock_cycle)
      {
         return true;
      }
      ++live_vertex_it;
   }
   return false;
}

ParametricListBasedSpecialization::ParametricListBasedSpecialization(
    const ParametricListBased_Metric _parametric_list_based_metric)
    : parametric_list_based_metric(_parametric_list_based_metric)
{
}

std::string ParametricListBasedSpecialization::GetName() const
{
   switch(parametric_list_based_metric)
   {
      case ParametricListBased_Metric::DYNAMIC_MOBILITY:
         return "DynamicMobility";
      case ParametricListBased_Metric::STATIC_FIXED:
         return "StaticFixed";
      case ParametricListBased_Metric::STATIC_MOBILITY:
         return "StaticMobility";
      default:
         THROW_UNREACHABLE("");
   }
   return "";
}

HLSFlowStepSpecialization::context_t ParametricListBasedSpecialization::GetSignatureContext() const
{
   return ComputeSignatureContext(PARAMETRIC_LIST_BASED, static_cast<unsigned char>(parametric_list_based_metric));
}

parametric_list_based::parametric_list_based(const ParameterConstRef _parameters, const HLS_managerRef _HLSMgr,
                                             unsigned int _funId, const DesignFlowManager& _design_flow_manager,
                                             const HLSFlowStepSpecializationConstRef _hls_flow_step_specialization)
    : SchedulingStep(_parameters, _HLSMgr, _funId, _design_flow_manager, HLSFlowStep_Type::LIST_BASED_SCHEDULING,
                     _hls_flow_step_specialization ?
                         _hls_flow_step_specialization :
                         HLSFlowStepSpecializationConstRef(
                             new ParametricListBasedSpecialization(static_cast<ParametricListBased_Metric>(
                                 _parameters->getOption<unsigned int>(OPT_scheduling_priority))))),
      parametric_list_based_metric(GetPointer<const ParametricListBasedSpecialization>(hls_flow_step_specialization)
                                       ->parametric_list_based_metric),
      flow_graph(_HLSMgr->CGetFunctionBehavior(_funId)->GetOpGraph(FunctionBehavior::FLSAODG)),
      flow_graph_with_feedbacks(_HLSMgr->CGetFunctionBehavior(_funId)->GetOpGraph(FunctionBehavior::FFLSAODG)),
      ending_time(&_HLSMgr->CGetFunctionBehavior(_funId)->GetOpGraphsCollection()),
      clock_cycle(0.0),
      current_LP_II(0)
{
   debug_level = parameters->get_class_debug_level(GET_CLASS(*this));
}

void parametric_list_based::Initialize()
{
   SchedulingStep::Initialize();
   const auto FB = HLSMgr->CGetFunctionBehavior(funId);
   ending_time = OpVertexMap<double>(&FB->GetOpGraphsCollection());
   current_LP_II = 0;
   stalled_fu_types.clear();
   call_bus_steps.clear();
   stall_requests.clear();
}

static bool has_element_in_common(const std::set<std::string>& set1, const std::set<std::string>& set2)
{
   auto first1 = set1.begin(), last1 = set1.end(), first2 = set2.begin(), last2 = set2.end();
   while(first1 != last1 && first2 != last2)
   {
      if(*first1 < *first2)
      {
         ++first1;
      }
      else if(*first2 < *first1)
      {
         ++first2;
      }
      else
      {
         return true;
      }
   }
   return false;
}

void parametric_list_based::CheckSchedulabilityConditions(
    const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, OpGraph::vertex_descriptor& current_vertex,
    unsigned int current_cycle, double& current_starting_time, double& current_ending_time,
    double& current_stage_period, double current_cycle_starting_time, double current_cycle_ending_time,
    double setup_hold_time, double& phi_extra_time, double scheduling_mux_margins, bool unbounded,
    bool unbounded_chaining, bool RWFunctions, bool LoadStoreOp, const std::set<std::string>& proxy_functions_used,
    bool cstep_has_RET_conflict, unsigned int fu_type, const vertex2obj<unsigned int>& current_ASAP,
    const fu_bindingRef res_binding, Schedule& schedule, bool& predecessorsCond, bool& pipeliningCond,
    bool& cannotBeChained0, bool& chainingRetCond, bool& cannotBeChained1, bool& asyncCond, bool& cannotBeChained2,
    bool& cannotBeChained3, bool& MultiCond0, bool& MultiCond1, bool& LoadStoreFunctionConflict,
    bool& FunctionLoadStoreConflict, bool& proxyFunCond, bool unbounded_RW, bool seeMulticycle,
    bool capture_protected_result, bool is_current_vertex_bounded)
{
   predecessorsCond = current_ASAP.find(current_vertex) != current_ASAP.end() &&
                      current_ASAP.find(current_vertex)->second > current_cycle;
   if(predecessorsCond)
   {
      return;
   }
   auto ccst = current_cycle_starting_time + (10 * EPSILON);
   compute_starting_ending_time_asap(operations, current_vertex, fu_type, current_cycle, current_starting_time,
                                     current_ending_time, current_stage_period, cannotBeChained1, res_binding, schedule,
                                     phi_extra_time, setup_hold_time);
   const auto complex_op = (current_ending_time - current_starting_time) > setup_hold_time;
   const auto is_pipelined = HLS->allocation_information->get_initiation_time(fu_type, current_vertex) != 0;
   const auto n_cycles = HLS->allocation_information->get_cycles(fu_type, current_vertex, flow_graph);
   pipeliningCond = is_pipelined && (current_starting_time > ccst) &&
                    ((current_stage_period + current_starting_time + setup_hold_time + phi_extra_time +
                              (complex_op ? scheduling_mux_margins : 0) >
                          (current_cycle_ending_time) ||
                      unbounded_chaining));
   if(pipeliningCond)
   {
      return;
   }
   const auto& curr_node = flow_graph.CGetNodeInfo(current_vertex);
   const auto curr_vertex_type = curr_node.node_type;
   cannotBeChained0 =
       (current_starting_time >= current_cycle_ending_time) ||
       ((!is_pipelined && !(curr_vertex_type & TYPE_RET) && n_cycles == 0 && (current_starting_time > ccst)) &&
        (current_ending_time + setup_hold_time + phi_extra_time + (complex_op ? scheduling_mux_margins : 0) >
         current_cycle_ending_time) &&
        (current_ending_time - current_starting_time) > (10 * EPSILON));
   if(cannotBeChained0)
   {
      return;
   }
   chainingRetCond = (unbounded_chaining || cstep_has_RET_conflict) && (curr_vertex_type & TYPE_RET);
   if(chainingRetCond)
   {
      return;
   }
   if(cannotBeChained1)
   {
      return;
   }
   asyncCond = (current_starting_time > ccst) && (curr_vertex_type & TYPE_LOAD) &&
               HLS->allocation_information->is_one_cycle_direct_access_memory_unit(fu_type) &&
               (!HLS->allocation_information->is_readonly_memory_unit(fu_type) ||
                (!HLS->Param->isOption(OPT_rom_duplication) || !parameters->getOption<bool>(OPT_rom_duplication))) &&
               ((HLSMgr->Rmem->get_maximum_references(HLS->allocation_information->is_memory_unit(fu_type) ?
                                                          HLS->allocation_information->get_memory_var(fu_type) :
                                                          HLS->allocation_information->get_proxy_memory_var(fu_type))) >
                HLS->allocation_information->get_number_channels(fu_type));
   if(asyncCond)
   {
      return;
   }
   cannotBeChained2 = (current_starting_time > ccst) && !parameters->getOption<bool>(OPT_chaining);
   if(cannotBeChained2)
   {
      return;
   }
   MultiCond0 = (n_cycles > 1 && (unbounded_RW || unbounded) && !capture_protected_result) ||
                (seeMulticycle && !is_current_vertex_bounded) ||
                ((!is_pipelined && n_cycles > 0 && current_starting_time > ccst) &&
                 current_ending_time - (n_cycles - 1) * clock_cycle + setup_hold_time + phi_extra_time +
                         (complex_op ? scheduling_mux_margins : 0) >
                     current_cycle_ending_time);
   if(MultiCond0)
   {
      return;
   }
   MultiCond1 = current_ending_time + setup_hold_time + phi_extra_time + (complex_op ? scheduling_mux_margins : 0) >
                    current_cycle_ending_time &&
                unbounded && is_current_vertex_bounded && !capture_protected_result;
   if(MultiCond1)
   {
      return;
   }
   const auto curr_node_name = curr_node.GetOperation();
   const auto fid = curr_node.called.empty() ? 0U : *curr_node.called.begin();
   if(!HLSMgr->CGetCallGraphManager().GetRootFunctions().count(fid) && !HLSMgr->isOmpLambdaFunction(fid))
   {
      LoadStoreFunctionConflict = (curr_vertex_type & (TYPE_LOAD | TYPE_STORE | TYPE_MEMCPY)) && RWFunctions;
      if(LoadStoreFunctionConflict)
      {
         return;
      }
      FunctionLoadStoreConflict =
          (curr_vertex_type & TYPE_EXTERNAL) && (curr_vertex_type & TYPE_RW) && (LoadStoreOp || RWFunctions);
      if(FunctionLoadStoreConflict)
      {
         return;
      }
      proxyFunCond = (curr_vertex_type & TYPE_EXTERNAL) &&
                     (proxy_functions_used.count(curr_node_name) ||
                      (reachable_proxy_functions.count(curr_node_name) &&
                       has_element_in_common(proxy_functions_used, reachable_proxy_functions.at(curr_node_name))));
      if(proxyFunCond)
      {
         return;
      }
   }
   cannotBeChained3 = (current_starting_time > ccst) && (curr_vertex_type & TYPE_EXTERNAL) && !is_pipelined &&
                      n_cycles > 1 &&
                      !HLS->allocation_information->is_operation_PI_registered(flow_graph, current_vertex, fu_type);
   if(cannotBeChained3)
   {
      bool is_chained = false;
      for(const auto& e : flow_graph.in_edges(current_vertex))
      {
         const auto from_vertex = flow_graph.source(e);
         const auto& from_info = flow_graph.CGetNodeInfo(from_vertex);
         if(operations.find(from_vertex) == operations.end())
         {
            continue;
         }
         if(from_info.node_type & (TYPE_PHI | TYPE_VPHI))
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "---Skipping phi predecessor " + from_info.vertex_name);
            continue;
         }
         const auto cs_prev = schedule.get_cstep(from_vertex).second;
         if(cs_prev == current_cycle)
         {
            is_chained = true;
            break;
         }
      }
      cannotBeChained3 = false;
      if(is_chained)
      {
         cannotBeChained3 = current_ending_time - (n_cycles - 1) * clock_cycle + setup_hold_time + phi_extra_time +
                                HLS->allocation_information->EstimateControllerDelay() >
                            current_cycle_ending_time;
      }
   }
   if(cannotBeChained3)
   {
      return;
   }
}

const double parametric_list_based::EPSILON = 0.000000001;

#define CTRL_STEP_MULTIPLIER 1000

enum ResourceAttribute
{
   NONE = 0,
   RW_F = 1,
   LOAD_STORE_OP = 2,
   UNBOUNDED = 4,
   UNBOUNDED_RW = 8,
   SEEMULTICYCLE = 16,
   cstep_vuses_ARRAYs = 32
};

enum DConstraints
{
   cstep_vuses_others = 0
};

/// definition of the data structure used to check if a resource is available given a vertex
/// in case a vertex is not included in a map this mean that the used resources are zero.
/// First index is the functional unit type, second index is the controller node, third index is the condition
template <bool LPBB_predicate>
struct resource_table
{
   void init(unsigned int current_cycle, unsigned II);
   bool hasResource(unsigned fu);
   void initResource(unsigned fu, unsigned n);
   unsigned& getRefResource(unsigned fu);
   unsigned& getRefAttribute();
   unsigned& getRefAttribute(unsigned cs);
   unsigned getDConstraint(unsigned constraintID);
   unsigned setDConstraint(unsigned constraintID, unsigned value);
};

template <>
struct resource_table<true>
{
   void init(unsigned int _current_cycle, unsigned _II)
   {
      II = _II;
      if(used_resources.size() != II)
      {
         used_resources.resize(II);
      }
      if(Dconstraints.size() != II)
      {
         Dconstraints.resize(II);
      }
      if(used_attribute.size() != II)
      {
         used_attribute.resize(II, ResourceAttribute::NONE);
      }
      current_cycle = _current_cycle % II;
   }
   bool hasResource(unsigned fu)
   {
      return used_resources.at(current_cycle).find(fu) != used_resources.at(current_cycle).end();
   }
   void initResource(unsigned fu, unsigned n)
   {
      used_resources.at(current_cycle)[fu] = n;
   }
   unsigned& getRefResource(unsigned fu)
   {
      THROW_ASSERT(hasResource(fu), "unexpected condition");
      return used_resources.at(current_cycle).at(fu);
   }
   unsigned getDConstraint(unsigned constraintID)
   {
      if(Dconstraints.at(current_cycle).find(constraintID) == Dconstraints.at(current_cycle).end())
      {
         return 0;
      }
      return Dconstraints.at(current_cycle).at(constraintID);
   }
   void setDConstraint(unsigned constraintID, unsigned value)
   {
      if(Dconstraints.at(current_cycle).find(constraintID) == Dconstraints.at(current_cycle).end())
      {
         Dconstraints.at(current_cycle)[constraintID] = value;
      }
      else
      {
         Dconstraints.at(current_cycle)[constraintID] += value;
      }
   }
   unsigned& getRefAttribute()
   {
      return used_attribute.at(current_cycle);
   }
   unsigned& getRefAttribute(unsigned int cs)
   {
      return used_attribute.at(cs % II);
   }

 private:
   std::vector<CustomMap<unsigned int, unsigned int>> used_resources;
   std::vector<CustomMap<unsigned int, unsigned int>> Dconstraints;
   unsigned current_cycle{0};
   std::vector<unsigned int> used_attribute;
   unsigned II{0};
};
template <>
struct resource_table<false>
{
   void init(unsigned int, unsigned)
   {
      used_resources.clear();
      used_attribute = ResourceAttribute::NONE;
      Dconstraints.clear();
   }
   bool hasResource(unsigned fu)
   {
      return used_resources.find(fu) != used_resources.end();
   }
   void initResource(unsigned fu, unsigned n)
   {
      used_resources[fu] = n;
   }
   unsigned& getRefResource(unsigned fu)
   {
      THROW_ASSERT(hasResource(fu), "unexpected condition");
      return used_resources.at(fu);
   }
   unsigned& getRefAttribute()
   {
      return used_attribute;
   }
   unsigned& getRefAttribute(unsigned int)
   {
      return used_attribute;
   }
   unsigned getDConstraint(unsigned constraintID)
   {
      if(Dconstraints.find(constraintID) == Dconstraints.end())
      {
         return 0;
      }
      return Dconstraints.at(constraintID);
   }
   void setDConstraint(unsigned constraintID, unsigned value)
   {
      if(Dconstraints.find(constraintID) == Dconstraints.end())
      {
         Dconstraints[constraintID] = value;
      }
      else
      {
         Dconstraints[constraintID] += value;
      }
   }

 private:
   CustomMap<unsigned int, unsigned int> used_resources;
   CustomMap<unsigned int, unsigned int> Dconstraints;
   unsigned used_attribute{ResourceAttribute::NONE};
};

bool parametric_list_based::compute_minmaxII(
    std::list<OpGraph::vertex_descriptor>& bb_operations, const OpVertexSet& Operations, const unsigned int& ctrl_steps,
    unsigned bb_index, unsigned& minII, unsigned& maxII,
    std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>>& toBeScheduled)
{
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Computing resMII...");
   CustomUnorderedMap<unsigned, unsigned> ResourceContrainUse;
   /// compute resource constrained FU
   for(auto operation : Operations)
   {
      auto incResUse = [&](unsigned fu) {
         if(HLS->allocation_information->get_number_fu(fu) != INFINITE_UINT)
         {
            if(ResourceContrainUse.find(fu) == ResourceContrainUse.end())
            {
               ResourceContrainUse[fu] = 1;
            }
            else
            {
               ++ResourceContrainUse.at(fu);
            }
         }
      };
      unsigned fu_id;
      if(HLS->allocation_information->is_vertex_bounded_with(operation, fu_id))
      {
         incResUse(fu_id);
      }
      else
      {
         const auto& fu_set = HLS->allocation_information->can_implement_set(operation);
         for(auto fu : fu_set)
         {
            incResUse(fu);
         }
      }
   }
   const auto minIIBC = minII;
   double resMII = 1.0;
   for(auto fu : ResourceContrainUse)
   {
      auto newResMII = ceil(static_cast<double>(fu.second) / HLS->allocation_information->get_number_fu(fu.first));
      if(newResMII > resMII)
      {
         INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level,
                        "---   Res=" + HLS->allocation_information->get_fu_name(fu.first).first + "-" +
                            HLS->allocation_information->get_fu_name(fu.first).second + " #Op=" + STR(fu.second) +
                            " #Res=" + STR(HLS->allocation_information->get_number_fu(fu.first)) +
                            " newResMII=" + STR(newResMII));
      }
      resMII = std::max(resMII, newResMII);
   }
   INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level, "---  resMII=" + STR(resMII));
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Computing resMII...");
   /// compute recMII
   DAG_SSSP ssspSolver(Operations.size());
   CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned int> phi_to_position;
   unsigned int phi_curr = 1; /// the first one is reserved for the condition
   CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned int> operation_to_varindex;
   unsigned int next_var_index = 0;
   for(const auto operation : bb_operations)
   {
      //         INDENT_DBG_MEX(
      //             DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
      //             "---Creating variables for " + flow_graph.CGetNodeInfo(operation).vertex_name + " (executed by " +
      //             " " +
      //                 HLS->allocation_information->get_fu_name(HLS->allocation_information->GetFuType(operation)).first
      //                 +
      //                 ")  " + ": " + STR(next_var_index));
      if(Operations.count(operation) == 0)
      {
         continue;
      }
      if(flow_graph.CGetNodeInfo(operation).node_type & (TYPE_PHI | TYPE_VPHI))
      {
         phi_to_position.emplace(operation, phi_curr);
         ++phi_curr;
      }
      operation_to_varindex[operation] = next_var_index;
      next_var_index++;
   }
   toBeScheduled.clear();
   toBeScheduled.resize(phi_curr, {OpGraph::null_vertex(), OpGraph::null_vertex()});
   std::map<unsigned int, double> op_timing;
   std::map<unsigned, std::set<unsigned>> feedbacks;
   for(const auto operation : Operations)
   {
      auto opFuType = HLS->allocation_information->GetFuType(operation);
      auto timeLatency = HLS->allocation_information->GetTimeLatency(operation, opFuType);
      auto isPipelined = HLS->allocation_information->get_initiation_time(opFuType, operation) > 0;
      auto op_varindex = operation_to_varindex.at(operation);
      const auto& op_info = flow_graph.CGetNodeInfo(operation);
      auto is_cond_op = op_info.node_type & TYPE_MULTIIF;
      auto cycles = HLS->allocation_information->GetCycleLatency(operation);
      if(is_cond_op)
      {
         op_timing[op_varindex] = HLS->allocation_information->estimate_controller_delay_fb();
      }
      else
      {
         op_timing[op_varindex] = (isPipelined ? timeLatency.second : timeLatency.first);
         auto addCtrlDelay = parameters->getOption<double>(OPT_scheduling_mux_margins) != 0.0;
         if(addCtrlDelay)
         {
            op_timing[op_varindex] += HLS->allocation_information->EstimateControllerDelay();
         }
      }
      for(const auto& oe : flow_graph_with_feedbacks.out_edges(operation))
      {
         auto tgt = flow_graph_with_feedbacks.target(oe);
         const auto& tgt_info = flow_graph.CGetNodeInfo(tgt);
         auto isPartOf = Operations.find(tgt) != Operations.end();
         if(!isPartOf)
         {
            continue;
         }
         auto edge_type = flow_graph_with_feedbacks.GetSelector(oe);
         if(edge_type & DFG_SELECTOR)
         {
            const double edge_delay = [&]() -> double {
               const auto operation_bb = op_info.bb_index;
               const auto tgt_bb = flow_graph.CGetNodeInfo(tgt).bb_index;
               auto connection_contrib =
                   operation_bb == tgt_bb ? HLS->allocation_information->GetConnectionTime(operation, tgt, false) : 0.0;
               auto fsm_correction = (HLS->allocation_information->is_one_cycle_direct_access_memory_unit(opFuType) &&
                                      (!HLS->allocation_information->is_readonly_memory_unit(opFuType) ||
                                       (!parameters->isOption(OPT_rom_duplication) ||
                                        !parameters->getOption<bool>(OPT_rom_duplication))) &&
                                      HLSMgr->Rmem->get_maximum_references(
                                          HLS->allocation_information->is_memory_unit(opFuType) ?
                                              HLS->allocation_information->get_memory_var(opFuType) :
                                              HLS->allocation_information->get_proxy_memory_var(opFuType)) >
                                          HLS->allocation_information->get_number_channels(opFuType)) ?
                                         HLS->allocation_information->EstimateControllerDelay() :
                                         0.0;
               return fsm_correction + connection_contrib +
                      (isPipelined ? (cycles - 1) * clock_cycle + timeLatency.second : timeLatency.first);
            }();
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "---dependence delay " + op_info.vertex_name + "-" + tgt_info.vertex_name + " " +
                               STR(edge_delay));
            ssspSolver.add_edge(op_varindex, operation_to_varindex.at(tgt), -edge_delay);
         }
         else if((edge_type & (FB_DFG_SELECTOR | FB_ADG_AGG_SELECTOR | FB_ODG_AGG_SELECTOR)))
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "---feedback edge " + op_info.vertex_name + "-" + tgt_info.vertex_name + "(" +
                               STR(op_varindex) + ")");
            feedbacks[operation_to_varindex.at(tgt)].insert(op_varindex);
            if(tgt_info.node_type & (TYPE_PHI | TYPE_VPHI))
            {
               THROW_ASSERT(phi_to_position.find(tgt) != phi_to_position.end(),
                            "unexpected condition " + op_info.vertex_name + "-" + tgt_info.vertex_name);
               const auto position = phi_curr - phi_to_position.at(tgt);
               const auto previous = toBeScheduled.at(position);
               /// several feedback edges can enter one PHI, e.g. the stores, calls and loads that access the memory
               /// of a virtual PHI; the slot keeps the last one, and a store it displaces stays as a pair of its own.
               /// The other sources need no pair here: the data dependence analysis also adds a feedback edge from
               /// a memory access of iteration i to each access of iteration i+1 that depends on it, e.g. from a
               /// call that writes an array to the load that reads it, and that edge is a pair of its own (below),
               /// checked by postponing the access of iteration i+1. A virtual PHI only merges the versions of the
               /// memory, so it would also order accesses that do not conflict: checking every call against it
               /// makes a conv1d stream loop of bambu2hls4ml lose II=1, for a call that writes the output stream
               /// and the read of the input stream in the next iteration, which no edge connects
               if(previous.first != OpGraph::null_vertex() && previous.first != operation &&
                  (flow_graph.CGetNodeInfo(previous.first).node_type & TYPE_STORE))
               {
                  toBeScheduled.push_back(previous);
               }
               toBeScheduled.at(position) = {operation, tgt};
            }
            else
            {
               toBeScheduled.emplace_back(operation, tgt);
            }
         }
      }
      if(op_info.node_type & TYPE_MULTIIF)
      {
         toBeScheduled.at(0) = {operation, OpGraph::null_vertex()};
      }
   }
   ssspSolver.init();
   double recMII = 1.0;
   /// the variables of the recurrence that gives recMII, for the explanation of a refusal
   std::pair<unsigned, unsigned> recMII_edge(0, 0);
   auto setupDelay = HLS->allocation_information->get_setup_hold_time();
   for(const auto& back_edge : feedbacks)
   {
      std::vector<double> vals;
      auto start = back_edge.first;
      ssspSolver.exec(start, vals);
      for(auto dest : back_edge.second)
      {
         auto del = -vals.at(dest);
         if(del >= 0)
         {
            auto localDelay = del + op_timing.at(dest) + setupDelay;
            const auto destMII = round(localDelay / clock_cycle);
            if(destMII > recMII)
            {
               recMII_edge = {start, dest};
            }
            recMII = std::max(recMII, destMII);
         }
      }
   }
   INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level, "---  recMII=" + STR(recMII));
   minII = std::max(minII, static_cast<unsigned>(std::max(resMII, recMII)));
   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "---  minII=" + STR(minII));

   std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>> emptyVector;
   CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned> tabu_table_dummy;
   exec<false>(Operations, ctrl_steps, 0, emptyVector, 0, tabu_table_dummy);
   auto last_cs = HLS->Rsch->get_csteps();
   maxII = last_cs - ctrl_steps;

   if(minII >= maxII)
   {
      INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                     "---  Loop pipelining not interesting for loop (BB" + STR(bb_index) + ")");
      INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "---    Estimated maxII=" + STR(maxII));
      if(output_level >= OUTPUT_LEVEL_VERY_PEDANTIC)
      {
         /// what bounds minII, so that the code can be rewritten
         std::string bound;
         if(recMII >= resMII && static_cast<unsigned>(recMII) >= minIIBC && recMII > 1.0)
         {
            std::string carried;
            for(const auto& op_var : operation_to_varindex)
            {
               if(op_var.second == recMII_edge.first)
               {
                  const auto& op_info = flow_graph.CGetNodeInfo(op_var.first);
                  carried = " (" + op_info.vertex_name + ", " + op_info.GetOperation() + ")";
               }
            }
            bound = "a recurrence: a value carried from one iteration to the next" + carried +
                    " takes recMII=" + STR(recMII) +
                    " cycles to compute; shorten that computation, or split it (several partial accumulators, "
                    "for example)";
         }
         else if(resMII >= recMII && static_cast<unsigned>(resMII) >= minIIBC && resMII > 1.0)
         {
            bound = "the resources: resMII=" + STR(resMII) +
                    " (see Res= above); more units of the resource or fewer operations on it in the loop body";
         }
         else
         {
            bound = "the multi-cycle operations of the loop body, minimum II=" + STR(minIIBC);
         }
         INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level,
                        "---    Loop (BB" + STR(bb_index) + ") not pipelined: " +
                            (maxII <= 1 ?
                                 std::string("one iteration already takes a single cycle, so a pipeline "
                                             "cannot start iterations more often") :
                                 "its minimum initiation interval minII=" + STR(minII) +
                                     " is not below maxII=" + STR(maxII) +
                                     ", the cycles of one iteration scheduled alone. minII comes from " + bound));
      }
      return false;
   }
   for(auto& op : Operations)
   {
      HLS->Rsch->remove_sched(op);
   }
   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "---  maxII=" + STR(maxII));
   return true;
}

template <bool LPBB_predicate>
bool parametric_list_based::exec(
    const OpVertexSet& Operations, unsigned int current_cycle, unsigned LP_II,
    const std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>>& toBeScheduled,
    unsigned max_iteration_latency, CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned int>& tabu_table)
{
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "Executing parametric_list_based::exec...");
   THROW_ASSERT(Operations.size(), "At least one vertex is expected");
   const auto FB = HLSMgr->CGetFunctionBehavior(funId);
   const auto op_graph = FB->GetOpGraph(FunctionBehavior::CFG);
   const unsigned int return_type_index = [&]() -> unsigned int {
      const auto return_type = ir_helper::GetFunctionReturnType(HLSMgr->get_ir_manager()->GetIRNode(funId));
      return return_type ? return_type->index : 0;
   }();
   auto registering_output_p = HLSMgr->CGetCallGraphManager().GetRootFunctions().count(funId) && return_type_index &&
                               parameters->getOption<std::string>(OPT_registered_inputs) == "top";
   CustomUnorderedSet<OpGraph::vertex_descriptor> operations;
   for(auto op : Operations)
   {
      operations.insert(op);
   }

   /// The scheduling
   auto& schedule = *HLS->Rsch;

   /// the stalled calls (see StalledCycles) depend on the II of the loop
   current_LP_II = LPBB_predicate ? LP_II : 0U;

   /// Current ASAP
   vertex2obj<unsigned int> current_ASAP;

   /// The binding
   const auto res_binding = HLS->Rfu;

   /// Number of predecessors of a vertex already scheduled
   vertex2obj<size_t> scheduled_predecessors;

   double clock_period_resource_fraction = HLS->HLS_C->get_clock_period_resource_fraction();

   double scheduling_mux_margins =
       parameters->getOption<double>(OPT_scheduling_mux_margins) * HLS->allocation_information->mux_time_unit(32);

   /// The clock cycle
   clock_cycle = clock_period_resource_fraction * HLS->HLS_C->get_clock_period();
   if(clock_cycle < scheduling_mux_margins)
   {
      THROW_ERROR("Mux margins too constrained");
   }

   /// The setup+hold time delay
   double setup_hold_time = HLS->allocation_information->get_setup_hold_time();

   resource_ordering_functor r_functor(HLS->allocation_information);
   /// The set of resources for which the list of ready operations is not empty
   std::set<unsigned int, resource_ordering_functor> ready_resources(r_functor);

   /// Set of ready operations (needed for update priority)
   OpVertexSet ready_vertices(&FB->GetOpGraphsCollection());

   /// vertices still live at the beginning of the current control step
   cs_ordering_functor et_order(ending_time, op_graph);
   std::set<OpGraph::vertex_descriptor, cs_ordering_functor> live_vertices(et_order);

   /// select the type of graph
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Selecting the type of the graph...");

   /// Number of operation to be scheduled
   size_t operations_number = Operations.size();

   // long int cpu_time;
   /// compute asap and alap
   const auto get_aslap = [&]() {
      PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Computing asap and alap...");
      // START_TIME(cpu_time);
      ASLAP aslap(HLSMgr, HLS, operations, parameters, CTRL_STEP_MULTIPLIER);
      if(HLS->Rsch->num_scheduled() == 0)
      {
         aslap.compute_ASAP();
         aslap.compute_ALAP(ASLAP::ALAP_fast);
      }
      else
      {
         aslap.compute_ASAP(HLS->Rsch.get());
         auto est_upper_bound = static_cast<unsigned int>(operations_number);
         aslap.compute_ALAP(ASLAP::ALAP_with_partial_scheduling, HLS->Rsch.get(), nullptr, est_upper_bound);
      }
      //   STOP_TIME(cpu_time);
      //   if(output_level >= OUTPUT_LEVEL_VERY_PEDANTIC)
      //      INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level, "---Time to perform ASAP+ALAP scheduling: " +
      //      print_cpu_time(cpu_time) + " seconds");
      return aslap;
   };

   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Computing free input vertices...");
   /// compute the set of vertices without input edges.
   /// At least one vertex is expected
   for(auto operation : Operations)
   {
      /// Updating structure for already scheduled operations
      if(schedule.is_scheduled(operation))
      {
         live_vertices.insert(operation);
      }
      else
      {
         /// Check if all its predecessors have been scheduled. In this case the vertex is ready
         bool all_ready = true;
         for(const auto& ei : flow_graph.in_edges(operation))
         {
            auto source = flow_graph.source(ei);
            if(operations.find(source) != operations.end() && !schedule.is_scheduled(source))
            {
               all_ready = false;
               break;
            }
         }
         if(all_ready)
         {
            ready_vertices.insert(operation);
         }
      }
   }

   THROW_ASSERT(ready_vertices.size(), "At least one vertex is expected");
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Number of vertices: " + STR(ready_vertices.size()));

   /// Setting priority
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Setting priority...");
   refcount<priority_data<int>> Priority;
   switch(parametric_list_based_metric)
   {
      case ParametricListBased_Metric::STATIC_MOBILITY:
         Priority = refcount<priority_data<int>>(new priority_static_mobility(get_aslap()));
         break;
      case ParametricListBased_Metric::DYNAMIC_MOBILITY:
      {
         Priority = refcount<priority_data<int>>(
             new priority_dynamic_mobility(get_aslap(), ready_vertices, CTRL_STEP_MULTIPLIER));
         break;
      }
      case ParametricListBased_Metric::STATIC_FIXED:
      {
         CustomUnorderedMapUnstable<OpGraph::vertex_descriptor, int> priority_value;
         CustomMap<std::string, int> string_priority_value = HLS->HLS_C->get_scheduling_priority();
         for(auto op : Operations)
         {
            priority_value[op] = string_priority_value[flow_graph.CGetNodeInfo(op).vertex_name];
         }
         Priority = refcount<priority_data<int>>(new priority_fixed(priority_value));
         break;
      }
      default:
         THROW_UNREACHABLE("");
   }

   /// priory queues set up
   unsigned int n_resources = HLS->allocation_information->get_number_fu_types();
   PriorityQueues priority_queues(
       n_resources, std::set<OpGraph::vertex_descriptor, PrioritySorter>(PrioritySorter(Priority, flow_graph)));
   unsigned int cstep_vuses_others = 0;
   bool cstep_has_RET_conflict = false;
   /// phase (start cycle modulo its II) of the calls of each pipelined function scheduled in a pipelined loop
   CustomMap<unsigned int, unsigned int> start_phase;

   for(const auto rv : ready_vertices)
   {
      add_to_priority_queues(priority_queues, ready_resources, rv);
   }

   CustomUnorderedSet<OpGraph::vertex_descriptor> RW_stmts;
   compute_RW_stmts(RW_stmts, flow_graph, HLSMgr, funId);

   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   Starting scheduling...");
   resource_table<LPBB_predicate> used_resources;
   bool LPBB_satisfied = !LPBB_predicate;
   unsigned int already_sch = schedule.num_scheduled();
   auto initialCycle = current_cycle;
   CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned> infeasable_counter;
   /// The memory accesses of this function and those of the functions it calls share the memory bus and the ports of
   /// the memories reached through a proxy (see BusResources), so two of them cannot use the same resource in the same
   /// cycle, and in a pipelined loop not even in the same cycle modulo II. For each cycle (modulo II) these are the
   /// resources used by the memory operations scheduled in it and by the calls that access memory in it (see
   /// CallBusCycles), the latter with their functional unit and the cycle (modulo II) of their start.
   struct bus_call
   {
      unsigned int resource;
      unsigned int fu_type;
      unsigned int start_slot;
   };
   std::map<unsigned int, std::set<unsigned int>> bus_memory_ops;
   std::map<unsigned int, std::vector<bus_call>> bus_calls;
   const auto same_resource = [](unsigned int first, unsigned int second) -> bool {
      return first == second || first == ANY_BUS_RESOURCE || second == ANY_BUS_RESOURCE;
   };
   const auto bus_slot = [&](unsigned int cycle) -> unsigned int {
      return LPBB_predicate ? (cycle - initialCycle) % LP_II : cycle;
   };
   const auto is_bus_call = [&](OpGraph::vertex_descriptor v) -> bool {
      const auto type = flow_graph.CGetNodeInfo(v).node_type;
      return (type & TYPE_EXTERNAL) && (type & TYPE_RW) && RW_stmts.find(v) == RW_stmts.end();
   };
   /// A call that drives the bus only in some of its cycles: bus_calls replaces the RW_F attribute, which keeps every
   /// memory operation out of the cycles in which the unit is busy
   const auto is_pipelined_bus_call = [&](OpGraph::vertex_descriptor v, unsigned int fu) -> bool {
      return is_bus_call(v) && HLS->allocation_information->is_operation_bounded(flow_graph, v, fu) &&
             IsPipelinedFunction(flow_graph.CGetNodeInfo(v).GetOperation());
   };
   /// When this body waits for an unbounded operation, a call that nothing freezes goes on: its accesses fall in
   /// earlier cycles of the body than those counted without the wait, so the call keeps the bus from its start to its
   /// last access. Only a loop freezes a function during its waits, and only when the II of the function is above 1
   const auto body_waits = LPBB_predicate && std::any_of(operations.begin(), operations.end(), [&](const auto v) {
                              return !HLS->allocation_information->is_operation_bounded(
                                  flow_graph, v, HLS->allocation_information->GetFuType(v));
                           });
   const auto call_cycles = [&](OpGraph::vertex_descriptor call, unsigned int fu) -> std::set<bus_access> {
      const auto cycles = CallBusCycles(call, fu);
      if(!body_waits || (!FB->is_function_pipelined() && PipelinedFunctionII(call, fu) != 0U))
      {
         return cycles;
      }
      std::set<bus_access> all_cycles;
      for(const auto& [last_cycle, resource] : cycles)
      {
         for(auto cycle = 0U; cycle <= last_cycle; ++cycle)
         {
            all_cycles.emplace(cycle, resource);
         }
      }
      return all_cycles;
   };
   const auto has_bus_conflict = [&](OpGraph::vertex_descriptor call, unsigned int fu) -> bool {
      const auto start_slot = bus_slot(current_cycle);
      /// the calls of a pipelined function whose starts are a multiple of its II apart overlap as the iterations of its
      /// pipeline, whose schedule keeps their accesses apart. Different instances of the function can also start out of
      /// phase: then nothing keeps their accesses apart, and they are compared as those of any other call
      const auto function_II = is_pipelined_bus_call(call, fu) ?
                                   std::max(1U, HLS->allocation_information->get_initiation_time(fu, call)) :
                                   0U;
      const auto may_overlap = [&](const bus_call& other) -> bool {
         const auto distance = std::max(start_slot, other.start_slot) - std::min(start_slot, other.start_slot);
         return function_II != 0U && other.fu_type == fu && distance != 0U && distance % function_II == 0U;
      };
      const auto cycles = call_cycles(call, fu);
      return std::any_of(cycles.begin(), cycles.end(), [&](const bus_access& access) {
         const auto slot = bus_slot(current_cycle + access.first);
         const auto ops = bus_memory_ops.find(slot);
         if(ops != bus_memory_ops.end() &&
            std::any_of(ops->second.begin(), ops->second.end(),
                        [&](unsigned int resource) { return same_resource(resource, access.second); }))
         {
            return true;
         }
         const auto calls = bus_calls.find(slot);
         return calls != bus_calls.end() &&
                std::any_of(calls->second.begin(), calls->second.end(), [&](const bus_call& other) {
                   return same_resource(other.resource, access.second) && !may_overlap(other);
                });
      });
   };
   /// true when a memory operation started in the current cycle would meet the accesses of a call
   const auto meets_bus_call = [&](OpGraph::vertex_descriptor op, unsigned int fu) -> bool {
      const auto accesses =
          MemoryOperationBusCycles(*HLS->allocation_information, flow_graph.CGetNodeInfo(op).node_type, fu);
      return std::any_of(accesses.begin(), accesses.end(), [&](const bus_access& access) {
         const auto calls = bus_calls.find(bus_slot(current_cycle + access.first));
         return calls != bus_calls.end() &&
                std::any_of(calls->second.begin(), calls->second.end(),
                            [&](const bus_call& call) { return same_resource(call.resource, access.second); });
      });
   };
   /// the calls of each pipelined function that access memory and are still to be scheduled
   std::map<unsigned int, unsigned int> pending_bus_calls;
   for(const auto v : operations)
   {
      const auto fu = HLS->allocation_information->GetFuType(v);
      if(PipelinedFunctionII(v, fu) > 1U && is_pipelined_bus_call(v, fu))
      {
         ++pending_bus_calls[fu];
      }
   }
   while((schedule.num_scheduled() - already_sch) != operations_number)
   {
      used_resources.init(current_cycle - initialCycle, LP_II);
      unsigned int cstep_vuses_ARRAYs = used_resources.getRefAttribute() & ResourceAttribute::cstep_vuses_ARRAYs;
      bool unbounded = used_resources.getRefAttribute() & ResourceAttribute::UNBOUNDED;
      bool unbounded_chaining = false;
      bool unbounded_RW = used_resources.getRefAttribute() & ResourceAttribute::UNBOUNDED_RW;
      bool unbounded_RW_chaining = false;
      bool seeMulticycle = used_resources.getRefAttribute() & ResourceAttribute::SEEMULTICYCLE;
      unsigned int n_scheduled_ops = 0;
      const auto current_cycle_starting_time = double(current_cycle) * clock_cycle;
      const auto current_cycle_ending_time = double(current_cycle + 1) * clock_cycle;
      cstep_has_RET_conflict =
          ((schedule.num_scheduled() - already_sch) != operations_number - 1) ? registering_output_p : false;
      std::set<std::string> proxy_functions_used;
      PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                    "      schedule.num_scheduled() " + std::to_string(schedule.num_scheduled()));
      PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "      already_sch " + std::to_string(already_sch));
      PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                    "      operations_number " + std::to_string(operations_number));
      PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                    "      Scheduling in control step " + STR(current_cycle) +
                        " (Time: " + STR(current_cycle_starting_time) + ")");

      /// Operations which can be scheduled in this control step because precedences are satisfied, but they can't be
      /// scheduled in this control step for some reasons Index is the functional unit type
      CustomMap<unsigned int, OpVertexSet> black_list;

      /// Adding information about operation still live
      std::set<unsigned int> out_of_phase_units;
      /// the same, also within the first II cycles of the running call, when only another instance can take a start
      std::set<unsigned int> out_of_phase_instances;
      /// The functions shared through the proxies that the calls still running use (see SharedFunctionsOverlap): those
      /// that a running call calls in turn, at cycles not known here, and those called directly, unless their II is 1
      std::map<std::string, std::set<std::string>> shared_in_callers;
      std::set<std::string> shared_direct;
      auto live_vertex_it = live_vertices.begin();
      PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "         Considering live vertices...");
      while(live_vertex_it != live_vertices.end())
      {
         const auto& live_info = flow_graph.CGetNodeInfo(*live_vertex_it);
         auto fu_name = res_binding->get_assign(*live_vertex_it);
         const auto II = HLS->allocation_information->get_initiation_time(fu_name, *live_vertex_it);
         const bool result_pending = ending_time.find(*live_vertex_it)->second > current_cycle_ending_time;
         bool capture_protected_result = false;
         if(result_pending && LPBB_predicate &&
            HLS->allocation_information->is_capture_protected_result(flow_graph, *live_vertex_it, fu_name))
         {
            capture_protected_result = true;
         }
         if(result_pending && !capture_protected_result)
         {
            seeMulticycle = true;
            auto& attrib = used_resources.getRefAttribute();
            attrib = attrib | ResourceAttribute::SEEMULTICYCLE;
         }
         if(ending_time.at(*live_vertex_it) <= current_cycle_starting_time)
         {
            PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                          "            Vertex " + live_info.vertex_name + " dies");
            live_vertices.erase(*live_vertex_it);
            live_vertex_it = live_vertices.begin();
         }
         else
         {
            auto live_vertex_type = live_info.node_type;
            const auto is_bounded =
                HLS->allocation_information->is_operation_bounded(flow_graph, *live_vertex_it, fu_name);
            const auto latency = HLS->allocation_information->GetCycleLatency(*live_vertex_it);
            if(live_vertex_type & TYPE_STORE)
            {
               cstep_has_RET_conflict = true;
            }

            if(LPBB_predicate && (II > LP_II || (is_bounded && II == 0 && latency > LP_II)))
            {
               INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_VERY_PEDANTIC, output_level,
                              "pipelined schedule not feasible for vertex: " + live_info.vertex_name +
                                  "\n      mapped on resource " +
                                  HLS->allocation_information->get_fu_name(fu_name).first + "-" +
                                  HLS->allocation_information->get_fu_name(fu_name).second +
                                  "\n      II conflicts with the current resource (II=" + STR(II) + "-LP_II" +
                                  STR(LP_II) + "-L=" + STR(latency) + ")");
               tabu_table.clear();
               return false;
            }

            /// the control step, not the starting time divided by the clock period, which can fall just below it
            const auto live_start_cycle = schedule.get_cstep(*live_vertex_it).second;
            if(II == 0u || current_cycle < II + live_start_cycle)
            {
               bool schedulable;
               if(!used_resources.hasResource(res_binding->get_assign(*live_vertex_it)))
               {
                  used_resources.initResource(res_binding->get_assign(*live_vertex_it), 0);
               }
               schedulable =
                   BB_update_resources_use(used_resources.getRefResource(res_binding->get_assign(*live_vertex_it)),
                                           res_binding->get_assign(*live_vertex_it));
               auto is_a_RWFunctions = (live_vertex_type & TYPE_EXTERNAL) && (live_vertex_type & TYPE_RW) &&
                                       RW_stmts.find(*live_vertex_it) == RW_stmts.end() &&
                                       !is_pipelined_bus_call(*live_vertex_it, fu_name);
               auto& attrib = used_resources.getRefAttribute();
               if((attrib & ResourceAttribute::RW_F) && is_a_RWFunctions)
               {
                  schedulable = false;
               }
               else if(schedulable && is_a_RWFunctions)
               {
                  attrib = attrib | ResourceAttribute::RW_F;
               }
               auto is_LoadStoreOp = live_vertex_type & (TYPE_LOAD | TYPE_STORE);
               if((attrib & ResourceAttribute::LOAD_STORE_OP) && is_LoadStoreOp)
               {
                  schedulable = false;
               }
               else if(schedulable && is_LoadStoreOp)
               {
                  attrib = attrib | ResourceAttribute::LOAD_STORE_OP;
               }

               if(!schedulable)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "schedule not feasible");
                  tabu_table.clear();
                  return false;
               }
            }
            /// A pipelined function runs its stages in a cycle of II states and takes a new start only in the first
            /// one: while this call is running, no other call of the same function may start at a cycle that is not a
            /// multiple of II after it. Its latency is a multiple of II, also with the step that registers its
            /// inputs, so it is idle, back in its first state, once the call has ended. Only the start is forbidden:
            /// the unit is not busy (see PipelinedFunctionII).
            if(PipelinedFunctionII(*live_vertex_it, fu_name) > 1u && (current_cycle - live_start_cycle) % II != 0)
            {
               out_of_phase_instances.insert(fu_name);
               if(current_cycle >= II + live_start_cycle)
               {
                  out_of_phase_units.insert(fu_name);
               }
            }
            if(live_vertex_type & TYPE_EXTERNAL)
            {
               const auto live_function = live_info.GetOperation();
               for(const auto& shared : SharedFunctionsCalledBy(live_function))
               {
                  shared_in_callers[shared].insert(live_function);
               }
               /// II is 0 for a function that is not pipelined, which uses its unit until the call ends
               if(II == 0u || PipelinedFunctionII(*live_vertex_it, fu_name) > 1u)
               {
                  shared_direct.insert(live_function);
               }
            }
            PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                          "            Vertex " + live_info.vertex_name + " lives until " +
                              STR(ending_time.find(*live_vertex_it)->second));
            ++live_vertex_it;
         }
      }
      for(unsigned int fu_type = 0; fu_type < n_resources; ++fu_type)
      {
         if(priority_queues[fu_type].size())
         {
            ready_resources.insert(fu_type);
         }
      }

      CustomMap<unsigned int, OpVertexSet> postponed_resources;
      CustomMap<unsigned int, OpVertexSet> restarted_resources;
      bool do_again;

      auto prev_scheduled = schedule.num_scheduled();
      do
      {
         do_again = false;
         while(ready_resources.size())
         {
            const auto fu_type = *ready_resources.begin();
            ready_resources.erase(ready_resources.begin());
            THROW_ASSERT(fu_type != static_cast<unsigned>(-1), "");

            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "-->Considering functional unit type " + STR(fu_type) + "(" +
                               HLS->allocation_information->get_fu_name(fu_type).first + "-" +
                               HLS->allocation_information->get_fu_name(fu_type).second + ")" + " at clock cycle " +
                               STR(current_cycle));

            auto& queue = priority_queues[fu_type];
            /// Ignore empty list
            while(queue.size())
            {
               auto current_vertex = *(queue.begin());
               const auto& current_info = flow_graph.CGetNodeInfo(current_vertex);
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                              "---First operation ready for this unit is " + current_info.vertex_name);
               queue.erase(queue.begin());
#ifndef NDEBUG
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                              "-->Other ready operations (" + STR(queue.size()) + ") are:");
               for(const auto temp_operation : queue)
               {
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                 "---" + flow_graph.CGetNodeInfo(temp_operation).vertex_name + ": " +
                                     STR((*Priority)(temp_operation)));
               }
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--");
#endif
               /// Ignore already scheduled operation
               if(schedule.is_scheduled(current_vertex))
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "               Already scheduled");
                  /// remove current_vertex from the queue
                  continue;
               }
               /// true if operation is schedulable
               /// check if there exist enough resources available
               if(!used_resources.hasResource(fu_type))
               {
                  used_resources.initResource(fu_type, 0);
               }
               bool schedulable =
                   used_resources.getRefResource(fu_type) != HLS->allocation_information->get_number_fu(fu_type);
               auto update_Infeasible = [&]() -> bool {
                  unsigned infeasable_value;
                  if(infeasable_counter.find(current_vertex) == infeasable_counter.end())
                  {
                     infeasable_value = 1;
                     infeasable_counter[current_vertex] = infeasable_value;
                  }
                  else
                  {
                     ++infeasable_counter.at(current_vertex);
                     infeasable_value = infeasable_counter.at(current_vertex);
                  }
                  if(infeasable_value >= max_iteration_latency + LP_II)
                  {
                     tabu_table.clear();
                     return true;
                  }
                  return false;
               };
               /// a vertex held back by its tabu start is waiting for that cycle, not infeasible: it does not use the
               /// budget of update_Infeasible
               const auto held_by_tabu =
                   LPBB_predicate && tabu_table.count(current_vertex) && current_cycle < tabu_table.at(current_vertex);
               if(held_by_tabu)
               {
                  schedulable = false;
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                 "---too early for " + current_info.vertex_name + " " + STR(current_cycle));
               }
               if(const auto phase_II = PipelinedFunctionII(current_vertex, fu_type); schedulable && phase_II > 1u)
               {
                  /// The II of a pipelined loop is a multiple of phase_II, so the starts of the next iterations keep
                  /// the phase of the starts of this one: all the calls of the function must have the same phase.
                  /// Otherwise the loop stalls the function in a pattern, and then calls it only once per iteration.
                  /// Outside these loops another instance of the function could start out of phase, but then no cycle
                  /// is in phase with both running calls and the next ones wait for their end: only the last call does.
                  const auto phase_it = start_phase.find(fu_type);
                  if(LPBB_predicate ?
                         (phase_it != start_phase.end() && current_cycle % phase_II != phase_it->second) :
                         out_of_phase_units.count(fu_type) != 0 ||
                             (is_pipelined_bus_call(current_vertex, fu_type) && pending_bus_calls[fu_type] > 1U &&
                              out_of_phase_instances.count(fu_type) != 0))
                  {
                     schedulable = false;
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "---" + current_info.vertex_name + " out of phase with the running calls of " +
                                        HLS->allocation_information->get_fu_name(fu_type).first + " at cycle " +
                                        STR(current_cycle));
                  }
               }

               if(schedulable && (current_info.node_type & TYPE_EXTERNAL) &&
                  SharedFunctionsOverlap(current_info.GetOperation(), current_vertex, fu_type, shared_in_callers,
                                         shared_direct))
               {
                  schedulable = false;
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                 "---" + current_info.vertex_name +
                                     " uses a function shared with a running call at cycle " + STR(current_cycle));
               }

               if(LPBB_predicate)
               {
                  if(!schedulable && !held_by_tabu)
                  {
                     if(update_Infeasible())
                     {
                        INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                       "<--Schedule of operation " + current_info.vertex_name +
                                           " not feasible given this II=" + STR(LP_II));
                        return false;
                     }
                  }
               }
               if(!schedulable)
               {
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---No free resource");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               /// check compatibility
               bool postponed = false;
               auto curr_vertex_type = current_info.node_type;
               if(curr_vertex_type & (TYPE_LOAD | TYPE_STORE))
               {
                  bool is_array = HLS->allocation_information->is_direct_access_memory_unit(fu_type);
                  unsigned var = is_array ? (HLS->allocation_information->is_memory_unit(fu_type) ?
                                                 HLS->allocation_information->get_memory_var(fu_type) :
                                                 HLS->allocation_information->get_proxy_memory_var(fu_type)) :
                                            0;
                  if(is_array &&
                     (cstep_vuses_others + used_resources.getDConstraint(DConstraints::cstep_vuses_others)) &&
                     !HLSMgr->Rmem->is_private_memory(var))
                  {
                     postponed = true;
                  }
                  else if(!is_array && cstep_vuses_ARRAYs)
                  {
                     postponed = true;
                  }
                  /*
                  if(!postponed && !cstep_vuses_ARRAYs &&
                  ((cstep_vuses_others+used_resources.getDConstraint(DConstraints::cstep_vuses_others)) == 0))
                  {
                     for(auto cur_fu_type: ready_resources)
                     {
                        if(HLS->allocation_information->is_direct_access_memory_unit(cur_fu_type) ||
                  HLS->allocation_information->is_indirect_access_memory_unit(cur_fu_type))
                        {
                           vertex cand_vertex = priority_queues[cur_fu_type].top();
                           if((*Priority)(current_vertex)<(*Priority)(cand_vertex))
                              postponed = true;
                        }
                     }
                  }*/
               }
               if(postponed)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  MEMORY_CTRL cannot run together with BRAM direct accesses " +
                                    current_info.vertex_name + " mapped on " +
                                    HLS->allocation_information->get_fu_name(fu_type).first + " at cstep " +
                                    STR(current_cycle));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               if(LPBB_predicate)
               {
                  if(!schedulable)
                  {
                     if(update_Infeasible())
                     {
                        INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                       "<--Schedule of operation " + current_info.vertex_name +
                                           " not feasible given this II=" + STR(LP_II));
                        return false;
                     }
                  }
               }

               bool is_current_vertex_bounded =
                   HLS->allocation_information->is_operation_bounded(flow_graph, current_vertex, fu_type);

               bool is_live = check_if_is_live_in_next_cycle(live_vertices, current_cycle, schedule, ending_time,
                                                             clock_cycle, LPBB_predicate, flow_graph, HLS, false);
               /// the loop branch may close a stage while a unit with held inputs is in its initiation window
               bool is_live_branch = check_if_is_live_in_next_cycle(live_vertices, current_cycle, schedule, ending_time,
                                                                    clock_cycle, LPBB_predicate, flow_graph, HLS, true);
               bool is_live_chaining = check_if_is_live_in_next_cycle(
                   live_vertices, current_cycle, schedule, ending_time, clock_cycle, false, flow_graph, HLS, false);
               /// put these type of operations as last operation scheduled for the basic block
               if((curr_vertex_type & (TYPE_RET | TYPE_GOTO)) &&
                  (unbounded_chaining || unbounded_RW_chaining || is_live_chaining))
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of Control Vertex " + current_info.vertex_name +
                                    " postponed to the next cycle(1)");
                  continue;
               }
               else if((curr_vertex_type & TYPE_MULTIIF) && is_live_branch)
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of Control Vertex " + current_info.vertex_name +
                                    " postponed to the next cycle(2)");
                  continue;
               }
               else if(((!LPBB_predicate && (curr_vertex_type & TYPE_MULTIIF)) ||
                        (curr_vertex_type & (TYPE_RET | TYPE_GOTO))) &&
                       (((schedule.num_scheduled() - already_sch) != operations_number - 1)))
               {
                  if(postponed_resources.find(fu_type) == postponed_resources.end())
                  {
                     postponed_resources.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  postponed_resources.at(fu_type).insert(current_vertex);
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of Control Vertex " + current_info.vertex_name + " postponed ");
                  continue;
               }
               else if(LPBB_predicate && (curr_vertex_type & TYPE_MULTIIF) &&
                       (LP_II - 1) > ((current_cycle - initialCycle) % LP_II))
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of Control Vertex " + current_info.vertex_name +
                                    " postponed to the next cycle to satisfy loop pipelining constraints on the FSM");
                  continue;
               }
               else if((curr_vertex_type & TYPE_RET) &&
                       ((schedule.num_scheduled() - already_sch) == operations_number - 1) && n_scheduled_ops != 0 &&
                       registering_output_p)
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);

                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of Control Vertex " + current_info.vertex_name +
                                    " postponed to the next cycle to register the output");
                  continue;
               }
               else if(LPBB_predicate && (curr_vertex_type & TYPE_RET) &&
                       ((schedule.num_scheduled() - already_sch) == operations_number - 1) &&
                       (((current_cycle - initialCycle + HLS->input_steps) % LP_II) != (LP_II - 1)))
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);

                  PRINT_DBG_MEX(
                      DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                      "            Scheduling of return vertex " + current_info.vertex_name +
                          " postponed to the next cycle such that it will be scheduled in the last LP_II step");
                  continue;
               }
               else if(!is_current_vertex_bounded && RW_stmts.find(current_vertex) == RW_stmts.end() &&
                       (unbounded_RW || is_live))
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of unbounded " + current_info.vertex_name +
                                    " postponed to the next cycle");
                  schedulable = false;
               }
               else if(!is_current_vertex_bounded && RW_stmts.find(current_vertex) != RW_stmts.end() && unbounded)
               {
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "            Scheduling of unbounded RW interface " + current_info.vertex_name +
                                    " postponed to the next cycle");
                  schedulable = false;
               }
               if(!schedulable)
               {
                  if(LPBB_predicate)
                  {
                     if(update_Infeasible())
                     {
                        INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                       "<--Schedule of operation " + current_info.vertex_name +
                                           " not feasible given this II=" + STR(LP_II));
                        return false;
                     }
                  }
                  continue;
               }

               /// starting time of the operation
               double current_starting_time;

               /// ending time of the operation
               double current_ending_time;

               /// stage period for pipelined units
               double current_stage_period;

               double phi_extra_time;

               bool predecessorsCond = false, pipeliningCond = false, cannotBeChained0 = false, chainingRetCond = false,
                    cannotBeChained1 = false, asyncCond = false, cannotBeChained2 = false, cannotBeChained3 = false,
                    MultiCond0 = false, MultiCond1 = false, LoadStoreFunctionConflict = false,
                    FunctionLoadStoreConflict = false, proxyFunCond = false;

               const auto attrib = used_resources.getRefAttribute();
               bool RWFunctions = attrib & ResourceAttribute::RW_F;
               bool LoadStoreOp = attrib & ResourceAttribute::LOAD_STORE_OP;
               if(current_info.node_type & (TYPE_LOAD | TYPE_STORE | TYPE_MEMCPY))
               {
                  RWFunctions = RWFunctions || meets_bus_call(current_vertex, fu_type);
               }
               else if(is_bus_call(current_vertex))
               {
                  LoadStoreOp = has_bus_conflict(current_vertex, fu_type) ||
                                (LoadStoreOp && !is_pipelined_bus_call(current_vertex, fu_type));
               }
               const auto n_cycles = HLS->allocation_information->get_cycles(fu_type, current_vertex, flow_graph);
               const auto current_vertex_II = HLS->allocation_information->get_initiation_time(fu_type, current_vertex);
               auto local_unbounded = unbounded;
               auto local_unbounded_RW = unbounded_RW;
               const bool capture_protected_result =
                   LPBB_predicate &&
                   HLS->allocation_information->is_capture_protected_result(flow_graph, current_vertex, fu_type);
               if(LPBB_predicate && n_cycles > 1 && !capture_protected_result)
               {
                  for(auto it_current_cycle = current_cycle; it_current_cycle < current_cycle + n_cycles;
                      ++it_current_cycle)
                  {
                     const auto curr_attrib = used_resources.getRefAttribute(it_current_cycle - initialCycle);
                     local_unbounded = local_unbounded || curr_attrib & ResourceAttribute::UNBOUNDED;
                     local_unbounded_RW = local_unbounded_RW || curr_attrib & ResourceAttribute::UNBOUNDED_RW;
                  }
               }

               CheckSchedulabilityConditions(
                   operations, current_vertex, current_cycle, current_starting_time, current_ending_time,
                   current_stage_period, current_cycle_starting_time, current_cycle_ending_time, setup_hold_time,
                   phi_extra_time, scheduling_mux_margins, local_unbounded, unbounded_chaining, RWFunctions,
                   LoadStoreOp, proxy_functions_used, cstep_has_RET_conflict, fu_type, current_ASAP, res_binding,
                   schedule, predecessorsCond, pipeliningCond, cannotBeChained0, chainingRetCond, cannotBeChained1,
                   asyncCond, cannotBeChained2, cannotBeChained3, MultiCond0, MultiCond1, LoadStoreFunctionConflict,
                   FunctionLoadStoreConflict, proxyFunCond, local_unbounded_RW, seeMulticycle, capture_protected_result,
                   is_current_vertex_bounded);

               /// checking if predecessors have finished
               if(predecessorsCond)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  Depends on a live operation");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               else if(pipeliningCond)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  Pipelined unit cannot be chained: starting time is " +
                                    std::to_string(current_starting_time) + " stage period is " +
                                    std::to_string(current_stage_period));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               else if(cannotBeChained0)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  It cannot be chained: starting time is " +
                                    std::to_string(current_starting_time) + " ending time is " +
                                    std::to_string(current_ending_time));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               else if(chainingRetCond)
               {
                  PRINT_DBG_MEX(
                      DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                      "                  Chaining of return expression operation is not allowed by construction" +
                          (unbounded_chaining ? std::string("(unbounded)") : std::string("(bounded)")));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               else if(cannotBeChained1)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  Chaining with a store or a load or an unbounded in input is not "
                                "possible -> starting time " +
                                    std::to_string(current_starting_time) +
                                    " ending time: " + std::to_string(current_ending_time));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               /*
               else if(has_read_cond_with_non_direct_operations)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "                  READ_COND or MULTI_READ_COND
               cannot be chained with non-direct operations -> starting time " +
               std::to_string(current_starting_time) + " ending time: " +
               std::to_string(current_ending_time)); if(black_list.find(fu_type) == black_list.end())
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }*/
               else if(asyncCond)
               {
                  PRINT_DBG_MEX(
                      DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                      "                  Chaining with an asynchronous load is not possible -> starting time " +
                          std::to_string(current_starting_time) +
                          " ending time: " + std::to_string(current_ending_time));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               /*else if((current_starting_time > (current_cycle_starting_time)) && (GET_TYPE(flow_graph, current_v) &
               TYPE_STORE) && HLS->allocation_information->is_indirect_access_memory_unit(fu_type))
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "                  Chaining with a store is not
               possible -> starting time " + std::to_string(current_starting_time) + " ending time: "
               + std::to_string(current_ending_time)); if(black_list.find(fu_type) ==
               black_list.end()) black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               else if((current_starting_time > (current_cycle_starting_time)) && (curr_vertex_type & TYPE_LOAD) &&
               HLS->allocation_information->is_indirect_access_memory_unit(fu_type))
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "                  Chaining with a load is not
               possible -> starting time " + std::to_string(current_starting_time) + " ending time: "
               + std::to_string(current_ending_time)); if(black_list.find(fu_type) ==
               black_list.end()) black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }*/
               else if(cannotBeChained2)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  Chaining is possible but not allowed -> starting time " +
                                    std::to_string(current_starting_time) +
                                    " ending time: " + std::to_string(current_ending_time));
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               else if(MultiCond0)
               {
                  PRINT_DBG_MEX(
                      DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                      "                  First cycle of a Multi-cycles operations does not fit in the first period");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               else if(MultiCond1)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  Multi-cycles operations cannot be scheduled together with unbounded "
                                "operations");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               else if(LoadStoreFunctionConflict)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  Memory access operations may conflict with function calls");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               else if(FunctionLoadStoreConflict)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  function calls may conflict with memory access operations ");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               else if(proxyFunCond)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  proxy function may conflict with other functions calling the same "
                                "proxy function ");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  schedulable = false;
               }
               /*else if(store_in_chaining_with_load_in(current_cycle, current_vertex))
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "                  Load and store cannot be
               chained"); if(black_list.find(fu_type) == black_list.end()) black_list.emplace(fu_type,
               OpVertexSet(&FB->GetOpGraphsCollection())); black_list.at(fu_type).insert(current_vertex); continue;
               }*/
               else if(cannotBeChained3)
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  cannot be chained because critical path of the current function "
                                "plus the one of the called function are not compatible with the clock ");
                  if(black_list.find(fu_type) == black_list.end())
                  {
                     black_list.emplace(fu_type, OpVertexSet(&FB->GetOpGraphsCollection()));
                  }
                  black_list.at(fu_type).insert(current_vertex);
                  continue;
               }
               if(!schedulable)
               {
                  if(LPBB_predicate)
                  {
                     if(update_Infeasible())
                     {
                        INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                       "<--Schedule of operation " + current_info.vertex_name +
                                           " not feasible given this II=" + STR(LP_II));
                        return false;
                     }
                  }
                  continue;
               }

               /// scheduling is now possible
               ++n_scheduled_ops;
               /// update resource usage
               used_resources.getRefResource(fu_type)++;

               /// check if we have functions accessing the memory
               auto is_a_RWFunctions = (curr_vertex_type & TYPE_EXTERNAL) && (curr_vertex_type & TYPE_RW) &&
                                       RW_stmts.find(current_vertex) == RW_stmts.end();
               auto& attrib_update = used_resources.getRefAttribute();
               if(is_a_RWFunctions && !is_pipelined_bus_call(current_vertex, fu_type))
               {
                  attrib_update = attrib_update | ResourceAttribute::RW_F;
               }
               if(is_bus_call(current_vertex))
               {
                  for(const auto& [offset, resource] : call_cycles(current_vertex, fu_type))
                  {
                     bus_calls[bus_slot(current_cycle + offset)].push_back(
                         {resource, fu_type, bus_slot(current_cycle)});
                  }
               }
               else if(curr_vertex_type & (TYPE_LOAD | TYPE_STORE | TYPE_MEMCPY))
               {
                  for(const auto& [offset, resource] :
                      MemoryOperationBusCycles(*HLS->allocation_information, curr_vertex_type, fu_type))
                  {
                     bus_memory_ops[bus_slot(current_cycle + offset)].insert(resource);
                  }
               }

               if((curr_vertex_type & TYPE_EXTERNAL))
               {
                  auto curr_op_name = current_info.GetOperation();
                  if(HLSMgr->Rfuns->is_a_proxied_function(curr_op_name))
                  {
                     proxy_functions_used.insert(curr_op_name);
                  }
                  if(reachable_proxy_functions.find(curr_op_name) != reachable_proxy_functions.end())
                  {
                     for(const auto& p : reachable_proxy_functions.at(curr_op_name))
                     {
                        proxy_functions_used.insert(p);
                     }
                  }
               }

               /// check if we have unbounded resources
               if(!is_current_vertex_bounded && RW_stmts.find(current_vertex) == RW_stmts.end())
               {
                  PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                "                  " + current_info.vertex_name + " is unbounded");
                  THROW_ASSERT(!(is_live), "unexpected case");
                  double ex_time = HLS->allocation_information->get_execution_time(fu_type, current_vertex, flow_graph);
                  if(ex_time > clock_cycle)
                  {
                     THROW_WARNING("Operation execution time of the unbounded operation is greater than the clock "
                                   "period resource fraction (" +
                                   STR(clock_cycle) + ").\n\tExecution time " + STR(ex_time) + " of " +
                                   current_info.vertex_name + " of type " + current_info.GetOperation() +
                                   "\nThis may prevent meeting the timing constraints.\n");
                  }
                  unbounded = true;
                  unbounded_chaining = true;
                  attrib_update = attrib_update | ResourceAttribute::UNBOUNDED;
               }
               else if(!is_current_vertex_bounded && RW_stmts.find(current_vertex) != RW_stmts.end())
               {
                  unbounded_RW = true;
                  unbounded_RW_chaining = true;
                  attrib_update = attrib_update | ResourceAttribute::UNBOUNDED_RW;
               }
               else
               {
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                 "---" + current_info.vertex_name + " is bounded");
               }
               /// check if we have memory accesses
               if((curr_vertex_type & (TYPE_LOAD | TYPE_STORE)))
               {
                  attrib_update = attrib_update | ResourceAttribute::LOAD_STORE_OP;
               }

               /// update cstep_vuses
               if(curr_vertex_type & (TYPE_LOAD | TYPE_STORE))
               {
                  cstep_has_RET_conflict = (curr_vertex_type & (TYPE_STORE)) != 0;

                  bool is_array = HLS->allocation_information->is_direct_access_memory_unit(fu_type);
                  unsigned var = is_array ? (HLS->allocation_information->is_memory_unit(fu_type) ?
                                                 HLS->allocation_information->get_memory_var(fu_type) :
                                                 HLS->allocation_information->get_proxy_memory_var(fu_type)) :
                                            0;
                  if(!var || !HLSMgr->Rmem->is_private_memory(var))
                  {
                     if(HLS->allocation_information->is_direct_access_memory_unit(fu_type) &&
                        ((cstep_vuses_others + used_resources.getDConstraint(DConstraints::cstep_vuses_others)) == 0))
                     {
                        cstep_vuses_ARRAYs = 1;
                        attrib_update = attrib_update | ResourceAttribute::cstep_vuses_ARRAYs;
                     }
                     else
                     {
                        cstep_vuses_others =
                            1 + ((parameters->getOption<std::string>(OPT_memory_controller_type) != "D00" &&
                                  parameters->getOption<std::string>(OPT_memory_controller_type) != "D10") ?
                                     1 :
                                     0);
                        used_resources.setDConstraint(DConstraints::cstep_vuses_others, cstep_vuses_others);
                     }
                  }
               }
               if((curr_vertex_type & TYPE_EXTERNAL) && (curr_vertex_type & TYPE_RW))
               {
                  cstep_has_RET_conflict = true;
               }
               /// set the schedule information
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                              "---" + current_info.vertex_name + " scheduled at " + STR(current_cycle_starting_time));
               schedule.set_execution(current_vertex, current_cycle);
               if(const auto phase_II = PipelinedFunctionII(current_vertex, fu_type); phase_II > 1u)
               {
                  start_phase.emplace(fu_type, current_cycle % phase_II);
                  if(is_pipelined_bus_call(current_vertex, fu_type))
                  {
                     --pending_bus_calls[fu_type];
                  }
               }
               starting_time[current_vertex] = current_starting_time;
               if(!is_current_vertex_bounded &&
                  (current_ending_time + setup_hold_time + phi_extra_time + scheduling_mux_margins >
                   current_cycle_ending_time))
               {
                  ending_time[current_vertex] =
                      std::max(current_cycle_ending_time - setup_hold_time, starting_time[current_vertex]);
               }
               else
               {
                  ending_time[current_vertex] = current_ending_time;
               }
               auto current_statement = current_info.GetNodeId();
               schedule.starting_times[current_statement] = starting_time[current_vertex];
               schedule.ending_times[current_statement] = ending_time[current_vertex];
               THROW_ASSERT(ending_time[current_vertex] >= starting_time[current_vertex],
                            "unexpected condition " + STR(starting_time[current_vertex]) + " " +
                                STR(ending_time[current_vertex]));
               THROW_ASSERT(floor(ending_time[current_vertex] / clock_cycle + 0.0001) >= double(current_cycle),
                            current_info.vertex_name + " " + STR(ending_time[current_vertex]) + " " +
                                STR(current_cycle));
               schedule.set_execution_end(
                   current_vertex,
                   current_cycle + static_cast<unsigned int>(floor(ending_time[current_vertex] / clock_cycle) -
                                                             double(current_cycle)));
               if(is_current_vertex_bounded && ending_time[current_vertex] > current_cycle_ending_time &&
                  !capture_protected_result)
               {
                  if(!LPBB_predicate)
                  {
                     attrib_update = attrib_update | ResourceAttribute::SEEMULTICYCLE;
                  }
                  else if(current_vertex_II == 0U)
                  {
                     for(auto c = current_cycle; ending_time[current_vertex] > double(c + 1) * clock_cycle; ++c)
                     {
                        auto& pending_attrib = used_resources.getRefAttribute(c - initialCycle);
                        pending_attrib = pending_attrib | ResourceAttribute::SEEMULTICYCLE;
                     }
                  }
                  else
                  {
                     for(auto c = current_cycle + 1; ending_time[current_vertex] > double(c + 1) * clock_cycle; ++c)
                     {
                        auto& future_attrib = used_resources.getRefAttribute(c - initialCycle);
                        future_attrib = future_attrib | ResourceAttribute::SEEMULTICYCLE;
                     }
                  }
                  seeMulticycle = seeMulticycle || ((used_resources.getRefAttribute() | attrib_update) &
                                                    ResourceAttribute::SEEMULTICYCLE);
               }

               if(phi_extra_time > 0.0)
               {
                  HLS->allocation_information->GetConnectionTime(current_statement, 0, false);
               }
               ready_vertices.erase(current_vertex);

               /// set the binding information
               if(HLS->HLS_C->has_binding_to_fu(current_info.vertex_name))
               {
                  res_binding->bind(current_vertex, fu_type, 0);
               }
               else
               {
                  res_binding->bind(current_vertex, fu_type);
               }

               PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                             "                  Current cycles ends at " + STR(current_cycle_ending_time) +
                                 "  - operation ends at " + STR(ending_time[current_vertex]));
               if(ending_time[current_vertex] > current_cycle_ending_time)
               {
                  live_vertices.insert(current_vertex);
               }

               /// Check if some successors have become ready

               std::list<std::pair<std::string, OpGraph::vertex_descriptor>> successors;
               for(const auto& eo : flow_graph.out_edges(current_vertex))
               {
                  auto target = flow_graph.target(eo);
                  if(operations.find(target) != operations.end())
                  {
                     successors.emplace_back(flow_graph.CGetNodeInfo(target).vertex_name, target);
                  }
               }
               // successors.sort();

               for(auto& successor : successors)
               {
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Considering successor " + successor.first);
                  scheduled_predecessors[successor.second]++;
                  if(current_ASAP.find(successor.second) != current_ASAP.end())
                  {
                     current_ASAP.at(successor.second) = std::max(
                         static_cast<unsigned int>(floor(ending_time.find(current_vertex)->second / clock_cycle)),
                         current_ASAP.find(successor.second)->second);
                  }
                  else
                  {
                     current_ASAP.emplace(
                         successor.second,
                         static_cast<unsigned int>(floor(ending_time.find(current_vertex)->second / clock_cycle)));
                  }
                  /// check if to_v should be considered as ready
                  CustomUnorderedSet<OpGraph::vertex_descriptor> in_set;
                  for(const auto ei : flow_graph.in_edges(successor.second))
                  {
                     auto source = flow_graph.source(ei);
                     if(operations.find(source) != operations.end())
                     {
                        in_set.insert(source);
                     }
                  }
                  if(in_set.size() == scheduled_predecessors(successor.second))
                  {
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Become ready");
                     ready_vertices.insert(successor.second);
                     add_to_priority_queues(priority_queues, ready_resources, successor.second);
                  }
               }
            }
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Finished with unit type " + STR(fu_type));
         }
         if(!restarted_resources.empty())
         {
            for(const auto& bl : restarted_resources)
            {
               auto v_end = bl.second.end();
               for(auto v = bl.second.begin(); v != v_end; ++v)
               {
                  priority_queues[bl.first].insert(*v);
               }
               ready_resources.insert(bl.first);
            }
            restarted_resources.clear();
            if(prev_scheduled != schedule.num_scheduled())
            {
               do_again = true;
               PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                             "         Restarted the scheduling loop to accommodate restarted vertices: " +
                                 STR(prev_scheduled) + " vs " + STR(schedule.num_scheduled()));
               prev_scheduled = schedule.num_scheduled();
            }
         }
         if(!postponed_resources.empty())
         {
            for(const auto& bl : postponed_resources)
            {
               auto v_end = bl.second.end();
               for(auto v = bl.second.begin(); v != v_end; ++v)
               {
                  priority_queues[bl.first].insert(*v);
               }
               ready_resources.insert(bl.first);
            }
            postponed_resources.clear();
            if(black_list.empty())
            {
               do_again = true;
               PRINT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                             "         Restarted the scheduling loop to accommodate postponed vertices");
            }
         }
      } while(do_again);

      for(const auto& bl : black_list)
      {
         auto v_end = bl.second.end();
         for(auto v = bl.second.begin(); v != v_end; ++v)
         {
            priority_queues[bl.first].insert(*v);
         }
      }
      /// update priorities
      Priority->update();
      cstep_vuses_others = cstep_vuses_others > 0 ? cstep_vuses_others - 1 : 0;
      /// move to the next cycle
      ++current_cycle;
      if(LPBB_predicate && !LPBB_satisfied && (current_cycle - initialCycle) / LP_II)
      {
         for(const auto& op : toBeScheduled)
         {
            if(op.first != OpGraph::null_vertex() && op.second == OpGraph::null_vertex() &&
               !schedule.is_scheduled(op.first))
            {
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                              "operation " + flow_graph.CGetNodeInfo(op.first).vertex_name +
                                  " not scheduled before the last stage");
               tabu_table.clear();
               return false;
            }
         }
         LPBB_satisfied = true;
      }
   }
   /// check if FB edge meet the loop pipelining constraints
   if(LPBB_predicate)
   {
      CustomUnorderedSet<OpGraph::vertex_descriptor> feedback_last_vertices;
      for(const auto& [last_vertex, first_vertex] : toBeScheduled)
      {
         if(last_vertex != OpGraph::null_vertex() && first_vertex != OpGraph::null_vertex())
         {
            feedback_last_vertices.insert(last_vertex);
         }
      }

      /// the latest start a postponement may ask for: max_iteration_latency is the length of one iteration
      /// scheduled alone, and the modulo reservation can delay an operation further, up to the same budget
      /// update_Infeasible grants (max_iteration_latency + LP_II attempts); the bound keeps the retries finite
      const auto max_tabu_start = initialCycle + max_iteration_latency + LP_II;
      auto moved_feedback_last_vertex = false;
      /// every value carried from iteration i to iteration i+1 must be ready when its user starts, LP_II cycles
      /// later; minII counts such a value only through a path, inside the iteration, from its user back to its
      /// producer, so without one a schedule at LP_II can still violate it: check every pair here
      bool restart_fb_check = false;
      do
      {
         restart_fb_check = false;
         moved_feedback_last_vertex = false;
         for(const auto& [last_vertex, first_vertex] : toBeScheduled)
         {
            if(first_vertex != OpGraph::null_vertex())
            {
               THROW_ASSERT(last_vertex != OpGraph::null_vertex(), "unexpected condition");

               const auto cs_first_vertex = schedule.get_cstep(first_vertex).second;
               const auto cs_last_vertex = schedule.get_cstep(last_vertex).second;
               const auto& first_info = flow_graph.CGetNodeInfo(first_vertex);
#ifndef NDEBUG
               const auto& last_info = flow_graph.CGetNodeInfo(last_vertex);
#endif
               auto last_vertex_n_cycles = 1 + schedule.get_cstep_end(last_vertex).second - cs_last_vertex;
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                              "Analyzing operation pair " + first_info.vertex_name + " <- " + last_info.vertex_name +
                                  " csf=" + STR(cs_first_vertex) + " LP_II=" + STR(LP_II) +
                                  " csl=" + STR(cs_last_vertex) + " lvnc=" + STR(last_vertex_n_cycles));
               if(cs_first_vertex + LP_II < cs_last_vertex + last_vertex_n_cycles)
               {
                  /// the value of iteration i is ready too late for iteration i+1: the first cycle where first_vertex
                  /// of iteration i+1 can use it
                  const auto ready_cs = cs_last_vertex + last_vertex_n_cycles - LP_II;
                  /// ask the next scheduling attempt not to start first_vertex before start; the start of a vertex
                  /// only grows and is bounded by max_tabu_start, so the attempts end
                  const auto postpone = [&](unsigned start) {
                     if(start > max_tabu_start ||
                        (tabu_table.count(first_vertex) && tabu_table.at(first_vertex) >= start))
                     {
                        return false;
                     }
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "tabu added " + first_info.vertex_name + " " + STR(start));
                     tabu_table[first_vertex] = start;
                     return true;
                  };
                  if((first_info.node_type & (TYPE_PHI | TYPE_VPHI)) == 0)
                  {
                     /// a user that is not a PHI, e.g. the load of iteration i+1 after the store of iteration i, or a
                     /// store or call ordered after an operation of iteration i: postponing it inside its own
                     /// iteration keeps every dependence of the iteration
                     if(last_vertex != first_vertex && postpone(ready_cs))
                     {
                        return false;
                     }
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "operation pair " + first_info.vertex_name + " <- " + last_info.vertex_name +
                                        " not satisfying the loop pipelining constraints-1");
                     tabu_table.clear();
                     return false;
                  }
                  /// first vertex is a PHI vertex so we may move as we wish
                  /// try to legalize PHIs
                  /// compute ALAP of first_vertex
                  const auto opDFG = FB->GetOpGraph(FunctionBehavior::DFG);
                  /// check incoming edges
                  std::vector<HLS_manager::io_binding_type> var_read =
                      HLSMgr->get_required_values(HLS->functionId, first_vertex);
                  if(var_read.size() > 2)
                  {
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "PHI with more than two inputs cannot be moved from the first control step: " +
                                        first_info.vertex_name);
                     tabu_table.clear();
                     return false;
                  }

                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                 "starting computeLatestStep from vertex=" + first_info.vertex_name + " to vertex " +
                                     last_info.vertex_name);
                  std::list<OpGraph::vertex_descriptor> phi_list;
                  auto latest_cs = computeLatestStep(cs_last_vertex, opDFG, first_vertex, Operations, schedule,
                                                     (first_info.node_type & (TYPE_PHI | TYPE_VPHI)) ? 1 : 0, phi_list,
                                                     HLS->allocation_information->getConnectionOffset(),
                                                     feedback_last_vertices, moved_feedback_last_vertex);
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "latest_cs=" + STR(latest_cs));
                  for(auto p : phi_list)
                  {
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "rescheduling phi vertex=" + flow_graph.CGetNodeInfo(p).vertex_name);
                     move_later(schedule, p, latest_cs, feedback_last_vertices, moved_feedback_last_vertex);
                  }

                  if(moved_feedback_last_vertex)
                  {
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "---feedback source moved, restarting LPBB verification");
                     restart_fb_check = true;
                     break;
                  }

                  auto cs_ratio = (latest_cs - initialCycle) / LP_II;
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "cs_ratio=" + STR(cs_ratio));
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "initialCycle=" + STR(initialCycle));
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                 "cs_last_vertex=" + STR(cs_last_vertex) +
                                     " "
                                     "last_vertex_n_cycles=" +
                                     STR(last_vertex_n_cycles));
                  auto origlatest_cs = latest_cs;
                  if(cs_ratio != 0 && (latest_cs > (cs_ratio * LP_II + initialCycle)))
                  {
                     latest_cs = cs_ratio * LP_II + initialCycle;
                  }
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "latest_cs2=" + STR(latest_cs));
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "cs_first_vertex=" + STR(cs_first_vertex));
                  if(latest_cs > cs_first_vertex && (latest_cs + LP_II >= (cs_last_vertex + last_vertex_n_cycles)))
                  {
                     move_later(schedule, first_vertex, latest_cs, feedback_last_vertices, moved_feedback_last_vertex);
                  }
                  else if(origlatest_cs + LP_II >= cs_last_vertex + last_vertex_n_cycles)
                  {
                     latest_cs = (cs_ratio + 1) * LP_II + initialCycle;
                     if(!postpone(latest_cs))
                     {
                        tabu_table.clear();
                     }
                     return false;
                  }
                  else if(postpone((first_info.node_type & TYPE_PHI) ?
                                       /// a PHI goes to a stage boundary, where a producer ready in time gives
                                       /// the right pipeline copy unless it ends before the PHI (check below); the
                                       /// FSM ignores a virtual PHI, which only orders the memory operations
                                       initialCycle + ((ready_cs - initialCycle + LP_II - 1) / LP_II) * LP_II :
                                       ready_cs))
                  {
                     return false;
                  }
                  else
                  {
                     INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                                    "operation pair " + first_info.vertex_name + " <- " + last_info.vertex_name +
                                        " not satisfying the loop pipelining constraints:" + STR(cs_first_vertex) +
                                        "-" + STR(cs_last_vertex) + "-" + STR(latest_cs) + "-" +
                                        STR(last_vertex_n_cycles) + "-" + STR(initialCycle));
                     tabu_table.clear();
                     return false;
                  }
               }
            }
         }
      } while(restart_fb_check);
      /// FSMInfo::GetStepPhiIn/Out pick the pipeline copy of a PHI's value from the step where its producer ends,
      /// counted, as in the FSM, from the first step of the loop body. With the PHI at step o of phase r = o % II, the
      /// copy is the one of the previous iteration only when the producer ends at a step s with
      /// first <= s <= o + II - 1, where first is o for r = 0 and the next stage boundary after o otherwise. A producer
      /// that ends too early is postponed and the iteration scheduled again. The upper bound is the check above,
      /// checked again here: moving a PHI there can make it end too late for a PHI it feeds whose pair was already
      /// checked. A PHI moved in place up to its first user can be off a stage boundary; it moved there because its
      /// producer ends at the next boundary or later, so for it the lower bound is a safeguard.
      auto body_start = std::numeric_limits<unsigned>::max();
      for(const auto op : Operations)
      {
         if((flow_graph.CGetNodeInfo(op).node_type & (TYPE_VPHI | TYPE_GOTO)) == 0 && schedule.is_scheduled(op))
         {
            body_start = std::min(body_start, schedule.get_cstep(op).second);
         }
      }
      for(const auto& [last_vertex, first_vertex] : toBeScheduled)
      {
         if(first_vertex == OpGraph::null_vertex() || last_vertex == OpGraph::null_vertex() ||
            (flow_graph.CGetNodeInfo(first_vertex).node_type & TYPE_PHI) == 0)
         {
            continue;
         }
         const auto phi_step = schedule.get_cstep(first_vertex).second - body_start;
         const PhiFeedbackWindow window(phi_step, LP_II);
         const auto end_step = schedule.get_cstep_end(last_vertex).second - body_start;
         if(window.tooLate(end_step))
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "PHI " + flow_graph.CGetNodeInfo(first_vertex).vertex_name + " at step " + STR(phi_step) +
                               ": its producer ends at step " + STR(end_step) + ", too late");
            tabu_table.clear();
            return false;
         }
         if(window.tooEarly(end_step))
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "PHI " + flow_graph.CGetNodeInfo(first_vertex).vertex_name + " at step " + STR(phi_step) +
                               ": its producer ends at step " + STR(end_step) + ", before step " + STR(window.first));
            /// a PHI producer is left alone, since its own step decides which copy it reads
            const auto n_cycles = 1 + end_step + body_start - schedule.get_cstep(last_vertex).second;
            const auto start = window.first + body_start + 1 - n_cycles;
            if((flow_graph.CGetNodeInfo(last_vertex).node_type & (TYPE_PHI | TYPE_VPHI)) == 0 &&
               start <= max_tabu_start && (!tabu_table.count(last_vertex) || tabu_table.at(last_vertex) < start))
            {
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                              "tabu added " + flow_graph.CGetNodeInfo(last_vertex).vertex_name + " " + STR(start));
               tabu_table[last_vertex] = start;
               return false;
            }
            tabu_table.clear();
            return false;
         }
      }
   }

   const auto steps = current_cycle;
   if(LPBB_predicate && (steps - initialCycle) <= LP_II)
   {
      tabu_table.clear();
      return false;
   }
   schedule.set_csteps(steps);
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "   List Based finished");
   return true;
}

void parametric_list_based::move_later(Schedule& schedule, OpGraph::vertex_descriptor op, unsigned int cs,
                                       const CustomUnorderedSet<OpGraph::vertex_descriptor>& feedback_last_vertices,
                                       bool& moved_feedback_last_vertex) const
{
   const auto old_cs = schedule.get_cstep(op).second;
   if(cs <= old_cs)
   {
      return;
   }
   schedule.remove_sched(op);
   schedule.set_execution(op, cs);
   schedule.set_execution_end(op, cs);
   const auto statement = flow_graph.CGetNodeInfo(op).GetNodeId();
   const auto delta_time = (cs - old_cs) * clock_cycle;
   schedule.starting_times[statement] += delta_time;
   schedule.ending_times[statement] += delta_time;
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "---vertex=" + flow_graph.CGetNodeInfo(op).vertex_name + " rescheduled at pos=" + STR(cs));
   if(feedback_last_vertices.count(op))
   {
      moved_feedback_last_vertex = true;
   }
}

// approximate function. It works in most of the cases. A more complex function is needed.
unsigned parametric_list_based::computeLatestStep(
    unsigned cs_last_vertex, const OpGraph& opDFG, OpGraph::vertex_descriptor first_vertex,
    const OpVertexSet& Operations, Schedule& schedule, unsigned level, std::list<OpGraph::vertex_descriptor>& phi_list,
    double connectionOffset, const CustomUnorderedSet<OpGraph::vertex_descriptor>& feedback_last_vertices,
    bool& moved_feedback_last_vertex)
{
   auto latest_cs = cs_last_vertex;
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "first vertex " + flow_graph.CGetNodeInfo(first_vertex).vertex_name);
   for(const auto& eo : opDFG.out_edges(first_vertex))
   {
      auto target = opDFG.target(eo);
      if(Operations.find(target) != Operations.end())
      {
         const auto& tgt_info = opDFG.CGetNodeInfo(target);
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "target vertex " + tgt_info.vertex_name);
         const auto target_index = opDFG.CGetNodeInfo(target).GetNodeId();
         const auto target_starting_time = schedule.GetStartingTime(target_index);
         const auto target_ending_time = schedule.GetEndingTime(target_index);
         if((target_ending_time - target_starting_time) < (connectionOffset + 10 * EPSILON))
         {
            if(level == 1 && tgt_info.node_type & (TYPE_PHI | TYPE_VPHI))
            {
               /// do not move second level PHIs
               INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "level 1 vertex=" + tgt_info.vertex_name);
            }
            else
            {
               unsigned fu_id;
               unsigned int number_fu = INFINITE_UINT;
               if(!HLS->allocation_information->is_vertex_bounded_with(target, fu_id))
               {
                  number_fu = HLS->allocation_information->min_number_of_resources(target);
               }
               else if(!HLS->allocation_information->is_vertex_bounded(fu_id))
               {
                  number_fu = HLS->allocation_information->get_number_fu(fu_id);
               }
               if(number_fu == INFINITE_UINT &&
                  HLS->allocation_information->is_operation_bounded(opDFG, target, HLS->Rfu->get_assign(target)))
               {
                  auto currentCSTarget = schedule.get_cstep(target).second;
                  auto latestCSTarget =
                      computeLatestStep(cs_last_vertex, opDFG, target, Operations, schedule, level + 1, phi_list,
                                        connectionOffset, feedback_last_vertices, moved_feedback_last_vertex);
                  INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "latestCSTarget=" + STR(latestCSTarget));
                  if(latestCSTarget > currentCSTarget)
                  {
                     if(level == 0 && tgt_info.node_type & (TYPE_PHI | TYPE_VPHI))
                     {
                        phi_list.push_back(target);
                     }
                     move_later(schedule, target, latestCSTarget, feedback_last_vertices, moved_feedback_last_vertex);
                  }
               }
            }
         }
         auto cs_tgt_vertex = schedule.get_cstep(target).second;
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                        "cs_tgt_vertex " + STR(cs_tgt_vertex) + " of vertex " + tgt_info.vertex_name +
                            " latest_cs=" + STR(latest_cs));
         if(cs_tgt_vertex < latest_cs)
         {
            latest_cs = cs_tgt_vertex;
         }
      }
   }
   return latest_cs;
}

void parametric_list_based::compute_starting_ending_time_asap(
    const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, OpGraph::vertex_descriptor v,
    const unsigned int fu_type, const unsigned int cs, double& current_starting_time, double& current_ending_time,
    double& stage_period, bool& cannot_be_chained, fu_bindingRef res_binding, const Schedule& schedule,
    double& phi_extra_time, double setup_hold_time)
{
   const auto& op_info = flow_graph.CGetNodeInfo(v);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "-->Computing starting and ending time " + op_info.vertex_name);
   current_starting_time = double(cs) * clock_cycle;
   bool is_load_store = op_info.node_type & (TYPE_LOAD | TYPE_STORE);
   bool is_cond_op = op_info.node_type & TYPE_MULTIIF;
   bool no_chaining_of_load_and_store = parameters->getOption<bool>(OPT_do_not_chain_memories) &&
                                        (check_LOAD_chaining(operations, v, cs, schedule) || is_load_store);
   cannot_be_chained =
       is_load_store && check_non_direct_operation_chaining(operations, v, fu_type, cs, schedule, res_binding);
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level,
                 "                  Initial value of cannot_be_chained=" +
                     (cannot_be_chained ? std::string("T") : std::string("F")));
   for(const auto ei : flow_graph.in_edges(v))
   {
      auto from_vertex = flow_graph.source(ei);
      const auto& from_info = flow_graph.CGetNodeInfo(from_vertex);
      if(operations.find(from_vertex) == operations.end())
      {
         continue;
      }
      if(from_info.node_type & (TYPE_PHI | TYPE_VPHI))
      {
         INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Skipping phi predecessor " + from_info.vertex_name);
         continue;
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Considering predecessor " + from_info.vertex_name);
      bool isDfgEdge = flow_graph_with_feedbacks.GetSelector(ei) & (DFG_SCA_SELECTOR | FB_DFG_SCA_SELECTOR);
      unsigned int from_fu_type = res_binding->get_assign(from_vertex);
      const auto cs_prev = schedule.get_cstep(from_vertex).second;
      const double fsm_correction = [&]() -> double {
         if(!isDfgEdge)
         {
            return 0.0;
         }
         if(is_cond_op)
         {
            return HLS->allocation_information->estimate_controller_delay_fb();
         }
         if(parameters->getOption<double>(OPT_scheduling_mux_margins) != 0.0)
         {
            return HLS->allocation_information->EstimateControllerDelay();
         }
         if(cs == cs_prev && HLS->allocation_information->is_one_cycle_direct_access_memory_unit(from_fu_type) &&
            (!HLS->allocation_information->is_readonly_memory_unit(from_fu_type) ||
             (!parameters->isOption(OPT_rom_duplication) || !parameters->getOption<bool>(OPT_rom_duplication))) &&
            HLSMgr->Rmem->get_maximum_references(HLS->allocation_information->is_memory_unit(from_fu_type) ?
                                                     HLS->allocation_information->get_memory_var(from_fu_type) :
                                                     HLS->allocation_information->get_proxy_memory_var(from_fu_type)) >
                HLS->allocation_information->get_number_channels(from_fu_type))
         {
            return HLS->allocation_information->EstimateControllerDelay();
         }
         return 0.0;
      }();
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---Controller correction=" + STR(fsm_correction));
      auto from_statement = from_info.GetNodeId();
      auto v_statement = op_info.GetNodeId();
      double connection_time = (isDfgEdge && schedule.get_cstep_end(from_vertex).second == cs) ?
                                   HLS->allocation_information->GetConnectionTime(from_statement, v_statement, false) :
                                   0.0;
      /// ending time is equal to the connection time plus the controller time and
      /// the operation ending time
      double local_ending_time = connection_time + fsm_correction + ending_time.find(from_vertex)->second;
      current_starting_time = std::max(current_starting_time, local_ending_time);
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                     "---current_starting_time of " + op_info.vertex_name + " updated to " +
                         STR(current_starting_time));

      /// Check for chaining
      if(schedule.get_cstep_end(from_vertex).second == cs)
      {
         if(no_chaining_of_load_and_store)
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                           "---no_chaining_of_load_and_store " + from_info.vertex_name + " cs end " +
                               STR(schedule.get_cstep_end(from_vertex).second));
            cannot_be_chained = true;
         }
         if(!HLS->allocation_information->CanBeChained(from_vertex, v))
         {
            INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "---cannot_be_chained " + from_info.vertex_name);
            cannot_be_chained = true;
         }
      }
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--");
   }

   double op_execution_time;
   compute_exec_stage_time(fu_type, stage_period, cs, flow_graph, v, op_execution_time, phi_extra_time,
                           current_starting_time, setup_hold_time);

   current_ending_time = current_starting_time + op_execution_time;

   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                  "<--Operation " + op_info.vertex_name + " starts at " + STR(current_starting_time) + " and ends at " +
                      STR(current_ending_time) + " execution time " + STR(op_execution_time) + " stage period " +
                      STR(stage_period) + " phi_extra_time " + STR(phi_extra_time));
}

void parametric_list_based::compute_exec_stage_time(const unsigned int fu_type, double& stage_period,
                                                    const unsigned int cs, const OpGraph& op_graph,
                                                    OpGraph::vertex_descriptor v, double& op_execution_time,
                                                    double& phi_extra_time, double current_starting_time,
                                                    double setup_hold_time)
{
   const auto& op_info = flow_graph.CGetNodeInfo(v);
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "-->Computing exec stage time of " + op_info.vertex_name);
   std::tie(op_execution_time, stage_period) = HLS->allocation_information->GetTimeLatency(v, fu_type);

   /// check for PHIs attached to the output. They may require one or more muxes.
   phi_extra_time = HLS->allocation_information->GetConnectionTime(op_info.GetNodeId(), 0, false);

   double scheduling_mux_margins =
       parameters->getOption<double>(OPT_scheduling_mux_margins) * HLS->allocation_information->mux_time_unit(32);

   /// corrections for the memory controllers
   unsigned int n_cycles =
       std::max(1u, StalledCycles(fu_type, HLS->allocation_information->get_cycles(fu_type, v, flow_graph)));
   if((HLS->allocation_information->is_indirect_access_memory_unit(fu_type)) &&
      op_execution_time + setup_hold_time >= clock_cycle * n_cycles)
   {
      op_execution_time = clock_cycle * n_cycles - setup_hold_time - phi_extra_time - scheduling_mux_margins - EPSILON;
   }
   if((HLS->allocation_information->is_indirect_access_memory_unit(fu_type)) &&
      stage_period + setup_hold_time >= clock_cycle)
   {
      stage_period = clock_cycle - setup_hold_time - phi_extra_time - scheduling_mux_margins - EPSILON;
   }

   /// corrections in case the unit first fits in a clock period and then after all the additions does not fit anymore
   double initial_execution_time =
       HLS->allocation_information->get_execution_time(fu_type, v, flow_graph_with_feedbacks) -
       HLS->allocation_information->get_correction_time(
           fu_type, op_info.GetOperation(), static_cast<unsigned>(getVariablesScalarUse(flow_graph, v).size()));
   if(initial_execution_time + setup_hold_time < clock_cycle &&
      op_execution_time + setup_hold_time + phi_extra_time + scheduling_mux_margins >= clock_cycle)
   {
      op_execution_time = clock_cycle - setup_hold_time - phi_extra_time - scheduling_mux_margins - EPSILON;
      if(op_execution_time < 0)
      {
         op_execution_time = clock_cycle - setup_hold_time - scheduling_mux_margins - EPSILON;
         phi_extra_time = 0.0;
      }
   }
   if(HLS->allocation_information->get_initiation_time(fu_type, v) > 0 &&
      (stage_period + setup_hold_time + phi_extra_time + scheduling_mux_margins >= clock_cycle))
   {
      stage_period = clock_cycle - setup_hold_time - phi_extra_time - scheduling_mux_margins - EPSILON;
      if(stage_period < 0)
      {
         stage_period = clock_cycle - setup_hold_time - scheduling_mux_margins - EPSILON;
         phi_extra_time = 0.0;
      }
   }
   if(stage_period != 0.0)
   {
      /// recompute the execution time from scratch
      if(n_cycles > 1)
      {
         op_execution_time = clock_cycle * (n_cycles - 1);
         if(stage_period > clock_cycle)
         {
            op_execution_time += clock_cycle - EPSILON;
         }
         else
         {
            op_execution_time += stage_period;
         }
         op_execution_time -= current_starting_time - double(cs) * clock_cycle;
      }
      else
      {
         THROW_ERROR("unexpected case");
      }
   }
   /// Stage period has already been used for computing ending time of operation
   /// If the operation has registered inputs, the stage period of first stage is 0 (mux delay is described by
   /// connection time)
   if(HLS->allocation_information->is_operation_PI_registered(op_graph, v, HLS->allocation_information->GetFuType(v)))
   {
      stage_period = 0.0;
   }
   INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level, "<--Execution time is " + STR(op_execution_time));
}

unsigned int parametric_list_based::PipelinedFunctionII(OpGraph::vertex_descriptor op, unsigned int fu_type) const
{
   /// the proxy of a function shared by several callers has the timing of the function
   const auto library = HLS->allocation_information->get_fu_name(fu_type).second;
   if(!HLS->allocation_information->is_operation_bounded(flow_graph, op, fu_type) ||
      (library != WORK_LIBRARY && library != PROXY_LIBRARY))
   {
      return 0;
   }
   const auto II = HLS->allocation_information->get_initiation_time(fu_type, op);
   return II > 1u ? II : 0u;
}

bool parametric_list_based::IsPipelinedFunction(const std::string& name) const
{
   const auto function = HLSMgr->get_ir_manager()->GetFunction(name);
   return function && HLSMgr->CGetCallGraphManager().GetReachedBodyFunctions().count(function->index) &&
          HLSMgr->CGetFunctionBehavior(function->index)->is_function_pipelined();
}

std::set<std::string> parametric_list_based::SharedFunctionsCalledBy(const std::string& caller) const
{
   std::set<std::string> functions;
   const auto shared = reachable_proxy_functions.find(caller);
   if(shared != reachable_proxy_functions.end())
   {
      const auto& body_functions = HLSMgr->CGetCallGraphManager().GetReachedBodyFunctions();
      for(const auto& name : shared->second)
      {
         const auto function = HLSMgr->get_ir_manager()->GetFunction(name);
         if(function && body_functions.count(function->index))
         {
            functions.insert(name);
         }
      }
   }
   return functions;
}

bool parametric_list_based::SharedFunctionsOverlap(
    const std::string& called, OpGraph::vertex_descriptor op, unsigned int fu_type,
    const std::map<std::string, std::set<std::string>>& shared_in_callers,
    const std::set<std::string>& shared_direct) const
{
   if(shared_in_callers.count(called))
   {
      return true;
   }
   const auto& allocation_information = HLS->allocation_information;
   const auto same_caller_allowed =
       IsPipelinedFunction(called) && (allocation_information->get_number_fu(fu_type) == 1 ||
                                       allocation_information->get_initiation_time(fu_type, op) == 1);
   const auto shared_functions = SharedFunctionsCalledBy(called);
   return std::any_of(shared_functions.begin(), shared_functions.end(), [&](const auto& shared) {
      const auto callers = shared_in_callers.find(shared);
      return shared_direct.count(shared) ||
             (callers != shared_in_callers.end() &&
              (callers->second != std::set<std::string>{called} || !same_caller_allowed));
   });
}

double parametric_list_based::RegisteredInputsSlack() const
{
   constexpr auto always = std::numeric_limits<double>::max();
   constexpr auto never = 0.0;
   const auto& CGM = HLSMgr->CGetCallGraphManager();
   const auto option = parameters->getOption<std::string>(OPT_registered_inputs);
   const bool is_top = CGM.GetRootFunctions().count(funId);
   if(is_top && option == "top")
   {
      return always;
   }
   if(option == "no")
   {
      return never;
   }
   if(HLSMgr->isOmpLambdaFunction(funId))
   {
      return always;
   }
   if(is_top ? parameters->getOption<bool>(OPT_memory_mapped_top) : HLSMgr->hasToBeInterfaced(funId))
   {
      return never;
   }
   const auto fu_name = functions::GetFUName(funId, HLSMgr);
   if(option == "yes" || HLSMgr->Rfuns->is_a_proxied_function(fu_name))
   {
      return always;
   }
   /// the analysis has to be performed only on the reachable functions
   CustomUnorderedSet<CallGraph::vertex_descriptor> vertex_subset;
   for(const auto function_id : CGM.GetReachedBodyFunctions())
   {
      vertex_subset.insert(CGM.GetVertex(function_id));
   }
   const auto subgraph = CGM.CGetCallSubGraph(vertex_subset);
   size_t n_call_sites = 0;
   for(const auto& ie : subgraph.in_edges(CGM.GetVertex(funId)))
   {
      const auto& info = subgraph.CGetEdgeInfo(ie);
      n_call_sites += info.direct_call_points.size() + info.indirect_call_points.size();
   }
   HLS->call_sites_number = n_call_sites;
   INDENT_OUT_MEX(OUTPUT_LEVEL_VERBOSE, output_level, "---Number of function call sites = " + STR(n_call_sites));
   const auto has_constraint = HLSMgr->global_resource_constraints.count(std::make_pair(fu_name, WORK_LIBRARY)) != 0;
   const auto no_proxy =
       parameters->isOption(OPT_disable_function_proxy) && parameters->getOption<bool>(OPT_disable_function_proxy);
   if(n_call_sites <= 1 || !has_constraint ||
      (no_proxy && HLSMgr->CGetFunctionBehavior(funId)->is_function_pipelined()))
   {
      return never;
   }
   unsigned int n_levels = 0;
   for(; n_call_sites > (1u << n_levels); ++n_levels)
   {
      ;
   }
   return (n_levels * HLS->allocation_information->mux_time_unit(32)) +
          HLS->allocation_information->EstimateControllerDelay();
}

unsigned int parametric_list_based::StalledCycles(unsigned int fu_type, unsigned int cycles) const
{
   const auto stalled = stalled_fu_types.find(fu_type);
   if(stalled == stalled_fu_types.end() || cycles == 0 || current_LP_II == 0)
   {
      return cycles;
   }
   const auto active_cycles = (current_LP_II / stalled->second) * stalled->second;
   THROW_ASSERT(active_cycles, "the II of the loop is below the II of the function");
   /// the last cycle of the call is its (cycles-1)-th active cycle
   return ((cycles - 1) / active_cycles) * current_LP_II + (cycles - 1) % active_cycles + 1;
}

void parametric_list_based::FreezeSteps(OpGraph::vertex_descriptor call, unsigned int fu_type,
                                        const std::vector<OpGraph::vertex_descriptor>& wait_ops, unsigned int loop_II,
                                        unsigned int pattern_II, std::set<unsigned int>& pattern_steps,
                                        std::set<unsigned int>& wait_steps) const
{
   const auto start = HLS->Rsch->get_cstep(call).second;
   /// the function runs the steps 0..latency-1 of a call
   const auto latency = HLS->allocation_information->get_cycles(fu_type, call, flow_graph);
   /// out of every loop_II cycles of the caller, the function runs active_cycles of them
   const auto active_cycles = pattern_II ? (loop_II / pattern_II) * pattern_II : 0U;
   /// the step of the call reached after offset cycles of the caller
   const auto step_after = [&](unsigned int offset) {
      return active_cycles ? (offset / loop_II) * active_cycles + std::min(offset % loop_II, active_cycles) : offset;
   };
   for(auto step = active_cycles; active_cycles && step < latency; step += active_cycles)
   {
      pattern_steps.insert(step);
   }
   for(const auto wait_op : wait_ops)
   {
      /// the wait state follows the step in which the operation starts: the caller has run that step
      const auto resume = HLS->Rsch->get_cstep(wait_op).second + 1U;
      if(loop_II)
      {
         /// the calls of all the iterations in the pipeline are at the same offset modulo loop_II
         auto offset = (resume + loop_II - start % loop_II) % loop_II;
         for(offset = offset ? offset : loop_II; step_after(offset) < latency; offset += loop_II)
         {
            wait_steps.insert(step_after(offset));
         }
      }
      else if(resume > start && resume - start < latency)
      {
         wait_steps.insert(resume - start);
      }
   }
}

unsigned int parametric_list_based::CalledFunction(unsigned int fu_type) const
{
   const auto fu_name = HLS->allocation_information->get_fu_name(fu_type);
   if(fu_name.second != WORK_LIBRARY)
   {
      return 0;
   }
   for(const auto called : HLSMgr->CGetCallGraphManager().get_called_by(funId))
   {
      const auto called_HLS = HLSMgr->get_HLS(called);
      if(called_HLS && called_HLS->top && called_HLS->top->get_circ() &&
         called_HLS->top->get_circ()->get_typeRef()->id_type == fu_name.first)
      {
         return called;
      }
   }
   return 0;
}

std::string parametric_list_based::StallUnsupportedReason(unsigned int function_id) const
{
   if(!function_id)
   {
      return "the function is not known";
   }
   if(parameters->IsParameter("multi-proc-fsm") && parameters->GetParameter<int>("multi-proc-fsm") == 1)
   {
      return "the controllers are written with one process per output (multi-proc-fsm=1)";
   }
   const auto called_FB = HLSMgr->CGetFunctionBehavior(function_id);
   const auto called_HLS = HLSMgr->get_HLS(function_id);
   if(!called_FB->is_function_pipelined())
   {
      return "it is not pipelined";
   }
   if(called_FB->GetOMPInfo() && called_FB->GetOMPInfo()->context_count > 1U)
   {
      return "it has more than one context";
   }
   if(!called_HLS || !called_HLS->fsm_info || !called_HLS->Rfu || !called_HLS->allocation_information)
   {
      return "it is not synthesized yet";
   }
   if(called_HLS->fsm_info->hasDummyState)
   {
      return "it waits for operations of unbounded latency";
   }
   const auto called_graph = called_FB->GetOpGraph(FunctionBehavior::CFG);
   for(const auto op : called_HLS->operations)
   {
      const auto fu_type = called_HLS->Rfu->get_assign(op);
      const auto fu_name = called_HLS->allocation_information->get_fu_name(fu_type);
      if(fu_name.second == WORK_LIBRARY || fu_name.second == PROXY_LIBRARY)
      {
         return "it calls " + get_called_name(called_HLS, fu_type);
      }
      /// a multi-cycle unit with a start port of its own keeps running while the function is frozen
      const auto fu = GetPointer<functional_unit>(called_HLS->allocation_information->get_fu(fu_type));
      const auto fu_module = fu && fu->CM ? fu->CM->get_circ() : structural_objectRef();
      if(fu_module && fu_module->find_member(START_PORT_NAME, port_o_K, fu_module) &&
         called_HLS->allocation_information->get_initiation_time(fu_type, op) == 0 &&
         called_HLS->allocation_information->get_cycles(fu_type, op, called_graph) > 1 &&
         !called_HLS->allocation_information->is_stallable(fu_type))
      {
         return "it uses " + fu_name.first + ", which cannot be stalled";
      }
   }
   return "";
}

void parametric_list_based::ComputeRelationships(DesignFlowStepSet& relationship,
                                                 const DesignFlowStep::RelationshipType relationship_type)
{
   if(relationship_type == INVALIDATION_RELATIONSHIP)
   {
      /// the HLS of each function that got a stall input is executed again, and then the one of this function
      const auto design_flow_graph = design_flow_manager.CGetDesignFlowGraph();
      for(const auto function_id : stall_requests)
      {
         const auto step = design_flow_manager.GetDesignFlowStep(HLSFunctionStep::ComputeSignature(
             HLSFlowStep_Type::ALLOCATION, HLSFlowStepSpecializationConstRef(), function_id));
         THROW_ASSERT(step != DesignFlowGraph::null_vertex(), "the allocation of the stalled function is missing");
         relationship.insert(design_flow_graph->CGetNodeInfo(step)->design_flow_step);
      }
   }
   SchedulingStep::ComputeRelationships(relationship, relationship_type);
}

bool parametric_list_based::RegistersBusRequests() const
{
   const auto controller = parameters->getOption<std::string>(OPT_memory_controller_type);
   return controller != "D00" && controller != "D10";
}

std::set<unsigned int> parametric_list_based::BusResources(const AllocationInformation& allocation_information,
                                                           unsigned int fu_type) const
{
   if(!allocation_information.is_direct_access_memory_unit(fu_type))
   {
      return {MEMORY_BUS};
   }
   const auto var = allocation_information.is_memory_unit(fu_type) ?
                        allocation_information.get_memory_var(fu_type) :
                        allocation_information.get_proxy_memory_var(fu_type);
   std::set<unsigned int> resources;
   if(!HLSMgr->Rmem->is_private_memory(var))
   {
      resources.insert(MEMORY_BUS);
   }
   if(HLSMgr->Rmem->is_a_proxied_variable(var))
   {
      resources.insert(var);
   }
   return resources;
}

std::set<parametric_list_based::bus_access>
parametric_list_based::MemoryOperationBusCycles(const AllocationInformation& allocation_information,
                                                unsigned int node_type, unsigned int fu_type) const
{
   if(node_type & TYPE_MEMCPY)
   {
      return {{0U, ANY_BUS_RESOURCE}};
   }
   std::set<bus_access> accesses;
   for(const auto resource : BusResources(allocation_information, fu_type))
   {
      accesses.emplace(0U, resource);
   }
   if(!allocation_information.is_direct_access_memory_unit(fu_type) && RegistersBusRequests())
   {
      accesses.emplace(1U, MEMORY_BUS);
   }
   return accesses;
}

std::set<parametric_list_based::bus_access> parametric_list_based::CallBusCycles(OpGraph::vertex_descriptor op,
                                                                                 unsigned int fu_type) const
{
   if(!HLS->allocation_information->is_operation_bounded(flow_graph, op, fu_type))
   {
      return {{0U, ANY_BUS_RESOURCE}};
   }
   auto steps_it = call_bus_steps.find(fu_type);
   if(steps_it == call_bus_steps.end())
   {
      const auto latency = std::max(1U, HLS->allocation_information->get_cycles(fu_type, op, flow_graph));
      const auto& called = flow_graph.CGetNodeInfo(op).called;
      std::set<bus_access> steps;
      if(called.size() != 1U || !PipelinedFunctionBusSteps(*called.begin(), latency, steps))
      {
         for(auto step = 0U; step < latency; ++step)
         {
            steps.emplace(step, ANY_BUS_RESOURCE);
         }
      }
      steps_it = call_bus_steps.emplace(fu_type, std::move(steps)).first;
   }
   std::set<bus_access> cycles;
   for(const auto& [step, resource] : steps_it->second)
   {
      /// a loop that stalls the function delays its steps
      cycles.emplace(StalledCycles(fu_type, step + 1U) - 1U, resource);
      if(RegistersBusRequests() && step > 0U)
      {
         /// a stall does not hold a request already registered, which reaches the bus in the cycle after its step
         cycles.emplace(StalledCycles(fu_type, step), resource);
      }
   }
   return cycles;
}

bool parametric_list_based::PipelinedFunctionBusSteps(unsigned int called_id, unsigned int latency,
                                                      std::set<bus_access>& steps) const
{
   if(!HLSMgr->CGetCallGraphManager().GetReachedBodyFunctions().count(called_id) ||
      !HLSMgr->CGetFunctionBehavior(called_id)->is_function_pipelined())
   {
      return false;
   }
   const auto called_HLS = HLSMgr->get_HLS(called_id);
   if(!called_HLS || !called_HLS->Rsch || !called_HLS->Rfu || !called_HLS->allocation_information)
   {
      return false;
   }
   const auto called_graph = HLSMgr->CGetFunctionBehavior(called_id)->GetOpGraph(FunctionBehavior::CFG);
   auto first_step = std::numeric_limits<unsigned int>::max();
   auto last_step = 0U;
   std::set<bus_access> bus_steps;
   for(const auto called_op : called_HLS->operations)
   {
      const auto& called_info = called_graph.CGetNodeInfo(called_op);
      /// the entry and the exit have control steps of their own, in which the function does not run
      if(called_info.GetNodeId() == ENTRY_ID || called_info.GetNodeId() == EXIT_ID)
      {
         continue;
      }
      if(!called_HLS->Rsch->is_scheduled(called_op))
      {
         return false;
      }
      const auto start = called_HLS->Rsch->get_cstep(called_op).second;
      const auto end = called_HLS->Rsch->get_cstep_end(called_op).second;
      first_step = std::min(first_step, start);
      last_step = std::max(last_step, end);
      const auto node_type = called_info.node_type;
      std::set<bus_access> accesses;
      if(node_type & (TYPE_LOAD | TYPE_STORE))
      {
         accesses = MemoryOperationBusCycles(*called_HLS->allocation_information, node_type,
                                             called_HLS->Rfu->get_assign(called_op));
      }
      else if((node_type & TYPE_MEMCPY) || ((node_type & TYPE_EXTERNAL) && (node_type & TYPE_RW)))
      {
         if(called_info.called.size() != 1U ||
            !PipelinedFunctionBusSteps(*called_info.called.begin(), end - start + 1U, accesses))
         {
            for(auto step = start; step <= end; ++step)
            {
               accesses.emplace(step - start, ANY_BUS_RESOURCE);
            }
         }
      }
      for(const auto& [step, resource] : accesses)
      {
         bus_steps.emplace(start + step, resource);
      }
   }
   /// the step that registers the inputs comes before the first one of the schedule. If the schedule does not span the
   /// latency of the call, the cycle in which its first step runs is not known
   const auto input_steps = called_HLS->input_steps;
   if(first_step > last_step || last_step - first_step + 1U + input_steps != latency)
   {
      return false;
   }
   for(const auto& [step, resource] : bus_steps)
   {
      steps.emplace(step - first_step + input_steps, resource);
   }
   return true;
}

bool parametric_list_based::BB_update_resources_use(unsigned int& used_resources, const unsigned int fu_type) const
{
   if(used_resources == HLS->allocation_information->get_number_fu(fu_type))
   {
      return false;
   }
   else
   {
      used_resources++;
      return true;
   }
}

void parametric_list_based::add_to_priority_queues(PriorityQueues& priority_queue,
                                                   std::set<unsigned int, resource_ordering_functor>& ready_resources,
                                                   OpGraph::vertex_descriptor v) const
{
   unsigned int fu_name;
   if(HLS->allocation_information->is_vertex_bounded_with(v, fu_name))
   {
      INDENT_DBG_MEX(DEBUG_LEVEL_VERY_PEDANTIC, debug_level,
                     "---" + flow_graph.CGetNodeInfo(v).vertex_name + " bound to " +
                         HLS->allocation_information->get_fu_name(fu_name).first);
      priority_queue[fu_name].insert(v);
      ready_resources.insert(fu_name);
   }
   else
   {
      for(const auto& fu_set : HLS->allocation_information->can_implement_set(v))
      {
         priority_queue[fu_set].insert(v);
         ready_resources.insert(fu_set);
      }
   }
}

void parametric_list_based::compute_function_topological_order()
{
   PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "compute function topological order...");
   const auto& CGM = HLSMgr->CGetCallGraphManager();
   std::list<OpGraph::vertex_descriptor> topology_sorted_vertex;
   CGM.GetCallGraph().TopologicalSort(topology_sorted_vertex);

   CustomOrderedSet<unsigned> reachable_functions = CGM.GetReachedFunctionsFrom(funId);

   std::list<unsigned int> topological_sorted_functions;
   for(auto v : topology_sorted_vertex)
   {
      auto fun_id = CGM.get_function(v);
      if(reachable_functions.find(fun_id) != reachable_functions.end())
      {
         topological_sorted_functions.push_front(fun_id);
      }
   }
   reachable_proxy_functions.clear();
   for(auto v : topological_sorted_functions)
   {
      auto curr_v_name = HLSMgr->CGetFunctionBehavior(v)->CGetBehavioralHelper()->GetFunctionName();
      if(HLSMgr->Rfuns->has_proxied_shared_functions(v))
      {
         for(const auto& p : HLSMgr->Rfuns->get_proxied_shared_functions(v))
         {
            reachable_proxy_functions[curr_v_name].insert(p);
         }
      }

      for(auto c : CGM.get_called_by(v))
      {
         auto called_name = HLSMgr->CGetFunctionBehavior(c)->CGetBehavioralHelper()->GetFunctionName();
         if(reachable_proxy_functions.find(called_name) != reachable_proxy_functions.end())
         {
            for(const auto& cp : reachable_proxy_functions.at(called_name))
            {
               reachable_proxy_functions[curr_v_name].insert(cp);
            }
         }
      }
   }
}

DesignFlowStep_Status parametric_list_based::InternalExec()
{
   long int step_time = 0;
   if(output_level >= OUTPUT_LEVEL_MINIMUM && output_level <= OUTPUT_LEVEL_PEDANTIC)
   {
      START_TIME(step_time);
   }
   const auto FB = HLSMgr->GetFunctionBehavior(funId);
   const auto bbg = FB->GetBBGraph();
   const auto op_graph = FB->GetOpGraph(FunctionBehavior::CFG);
   std::list<BBGraph::vertex_descriptor> vertices;
   bbg.TopologicalSort(vertices);
   auto ctrl_steps = 0u;
   /// compute single basic loop pipelinable
   CustomUnorderedSet<OpGraph::vertex_descriptor> LPBB;
   CustomUnorderedSet<OpGraph::vertex_descriptor> EndlessLPBB;
   CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned> tabu_table_dummy;
   std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>> emptyVector;

   if(output_level <= OUTPUT_LEVEL_PEDANTIC)
   {
      INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "");
   }
   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                  "-->Scheduling Information of function " + FB->CGetBehavioralHelper()->GetFunctionName() + ":");

   /// A single-block loop that only branches to itself: it ends, if ever, inside a function that it calls. The
   /// controller of a pipelined loop needs the exit edge. The graph with the feedback edges is used, because the exit
   /// of an inner loop can be the back edge of the loop around it.
   const auto fbbg = FB->GetBBGraph(FunctionBehavior::FBB);
   const auto never_exits = [&](const LoopConstRef& loop) {
      const auto header = loop->getHeader();
      for(const auto& oe : fbbg.out_edges(header))
      {
         if(fbbg.target(oe) != header)
         {
            return false;
         }
      }
      return true;
   };

   /// discrepancy not supported when loop pipelining is active
   if(!HLS->Param->isOption(OPT_discrepancy) || !HLS->Param->getOption<bool>(OPT_discrepancy))
   {
      for(const auto& loop : FB->getLoops()->getList())
      {
         if(loop->getLoopId() != 0 && !loop->isPipelinable() && output_level >= OUTPUT_LEVEL_VERY_PEDANTIC)
         {
            /// only the innermost loops made of a single basic block are pipelined
            const auto header_bb = bbg.CGetNodeInfo(loop->getHeader()).block->number;
            INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level,
                           "---  Loop (BB" + STR(header_bb) + ") not considered for loop pipelining: " +
                               (loop->isInnermost() ?
                                    "its body has " + STR(loop->numBlocks()) +
                                        " basic blocks, the conditional code could not be merged into one; "
                                        "a body without branches, or with branches that can be predicated, is one "
                                        "block" :
                                    std::string("it contains other loops; unroll them fully to pipeline it")));
         }
         if(loop->isPipelinable() && never_exits(loop) &&
            bbg.CGetNodeInfo(loop->getHeader()).block->pipeline_conf.mode == bloc::PipelineMode::None)
         {
            INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level,
                           "---  Loop (BB" + STR(bbg.CGetNodeInfo(loop->getHeader()).block->number) +
                               ") not considered for loop pipelining: it never exits");
         }
         else if(loop->isPipelinable())
         {
            if(never_exits(loop))
            {
               /// requested by the user: an error only if its pipeline would be faster than the plain schedule
               EndlessLPBB.insert(loop->getHeader());
            }
            if(parameters->IsParameter("LP-BB-list"))
            {
               auto LP_BB_list = parameters->GetParameter<std::string>("LP-BB-list");
               auto lbs = string_to_container<std::vector<int>>(LP_BB_list, ",");
               auto bb = loop->getHeader();
               const auto& BBI = bbg.CGetNodeInfo(bb);
               // std::set<unsigned> lbs = {55 /*, 67, 72, 78, 88, 91*/};
               if(std::find(lbs.begin(), lbs.end(), BBI.block->number) != lbs.end())
               {
                  LPBB.insert(loop->getHeader());
               }
            }
            else
            {
               LPBB.insert(loop->getHeader());
            }
         }
      }
   }
   /// a loop the user asked to pipeline (#pragma HLS pipeline in its body) must not be silently left out of LPBB.
   /// Without a request an innermost single-block loop gets the smallest feasible II, or silently the plain schedule;
   /// a bare request gets the smallest feasible II, an II=N request exactly N, and failing either is an error. The II
   /// found is logged ("II=N solution found for loop (BBx)") and written as a loop_<BB> node of bambu_results.xml
   for(const auto& loop : FB->getLoops()->getList())
   {
      if(loop->isReducible() && LPBB.count(loop->getHeader()))
      {
         continue;
      }
      /// an irreducible loop has no header: the request is on its blocks
      blocRef block;
      if(loop->isReducible())
      {
         block = bbg.CGetNodeInfo(loop->getHeader()).block;
      }
      else
      {
         for(const auto v : loop->getBlocks())
         {
            if(bbg.CGetNodeInfo(v).block->pipeline_conf.mode != bloc::PipelineMode::None)
            {
               block = bbg.CGetNodeInfo(v).block;
               break;
            }
         }
      }
      if(!block || block->pipeline_conf.mode == bloc::PipelineMode::None)
      {
         continue;
      }
      /// the same request on the loop that contains this one is reported there, since that loop is not innermost
      /// (the header of the root loop is the entry block, which never carries a request)
      const auto same_request = [&](const LoopConstRef& other) {
         if(!other || !other->isReducible())
         {
            return false;
         }
         const auto& conf = bbg.CGetNodeInfo(other->getHeader()).block->pipeline_conf;
         return conf.mode == block->pipeline_conf.mode && conf.ii == block->pipeline_conf.ii;
      };
      if(same_request(loop->getParent()))
      {
         continue;
      }
      const auto request =
          "Loop pipelining" +
          (block->pipeline_conf.mode == bloc::PipelineMode::Fixed ? " with II=" + STR(block->pipeline_conf.ii) : "") +
          " requested by the user for loop (BB" + STR(block->number) + ")";
      if(HLS->Param->isOption(OPT_discrepancy) && HLS->Param->getOption<bool>(OPT_discrepancy))
      {
         THROW_ERROR(request + " not possible: loop pipelining is not supported with --discrepancy");
      }
      else if(!loop->isReducible())
      {
         THROW_ERROR(request + " not possible: the loop is irreducible");
      }
      else if(!loop->isInnermost())
      {
         /// a nested loop with this loop's own request: either the compiler split the loop into a nest, because an
         /// iteration can end on more than one path, and the request went to both loops, or the same pragma is in a
         /// nested loop that could not be fully unrolled; the IR cannot tell the two apart
         const auto same_sub = std::find_if(loop->getSubLoops().begin(), loop->getSubLoops().end(), same_request);
         if(same_sub != loop->getSubLoops().end())
         {
            THROW_ERROR(request + " not possible: the nested loop (BB" +
                        STR(bbg.CGetNodeInfo((*same_sub)->getHeader()).block->number) +
                        ") has the same request. Either the compiler turned the loop into a loop nest because an "
                        "iteration can end on more than one path (for example a counter updated in both branches of "
                        "an if): rewrite the loop so that every iteration ends on the same path, for example with ?: "
                        "instead of if/else; or the same pragma is in a nested loop that could not be fully unrolled "
                        "(variable trip count or unroll pragma of its own)");
         }
         /// the front-end asked to fully unroll the nested loops: one remains when its trip count is not a
         /// compile-time constant or when it carries an unroll pragma of its own
         THROW_ERROR(request +
                     " not possible: the loop contains nested loops that could not be fully unrolled (variable trip "
                     "count or unroll pragma of their own)");
      }
      else if(loop->numBlocks() != 1)
      {
         THROW_ERROR(request + " not possible: the loop body has " + STR(loop->numBlocks()) + " basic blocks");
      }
      else
      {
         THROW_WARNING(request + " ignored: the loop is not in LP-BB-list");
      }
   }
   if(FB->is_function_pipelined() && vertices.size() != 3)
   {
      FB->disable_function_pipelining();
      THROW_WARNING("Disabled function pipelining: it is not possible when one or more loops are present or code "
                    "predication is not possible");
   }
   if(FB->is_function_pipelined())
   {
      const auto bb_entry = bbg.CGetGraphInfo().entry_vertex;
      const auto bb_exit = bbg.CGetGraphInfo().exit_vertex;
      for(auto v : vertices)
      {
         if(v != bb_entry && v != bb_exit)
         {
            LPBB.insert(v);
         }
      }
   }

   /// The least slack of the operations scheduled so far
   const auto minimum_slack = [&]() {
      double min_slack = std::numeric_limits<double>::max();
      for(const auto& operation : ending_time)
      {
         double realClock = HLS->HLS_C->get_clock_period();

         double endingTime = operation.second;
         const auto endControlStep = HLS->Rsch->get_cstep_end(operation.first).second;
         double slack = double(endControlStep + 1) * clock_cycle - endingTime + realClock - clock_cycle -
                        HLS->allocation_information->get_setup_hold_time();
         if(slack < 0)
         {
            slack = EPSILON / 2;
         }
         if(min_slack > slack)
         {
            PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level,
                          std::string("Operation constraining the maximum frequency:") +
                              op_graph.CGetNodeInfo(operation.first).vertex_name + " slack=" + STR(slack));
         }
         min_slack = std::min(min_slack, slack);
      }
      return min_slack;
   };
   /// Registered inputs of a pipelined function: its return is scheduled after counting their step, so the decision
   /// comes first. The slack is not known yet: when it is what decides, try_II schedules the function again.
   HLS->registered_inputs = false;
   const auto pipelined_inputs_slack = FB->is_function_pipelined() ? RegisteredInputsSlack() : 0.0;
   HLS->input_steps = pipelined_inputs_slack == std::numeric_limits<double>::max() ? 1u : 0u;

   /// initialize topological_sorted_functions
   compute_function_topological_order();
   for(const auto vi : vertices)
   {
      auto isLPBB = LPBB.find(vi) != LPBB.end();
      OpVertexSet operations(&FB->GetOpGraphsCollection());
      const auto& BBI = bbg.CGetNodeInfo(vi);
      const bloc::PipelineMode LPMode = BBI.block->pipeline_conf.mode;
      const unsigned userII = BBI.block->pipeline_conf.ii;
      auto bb_operations = BBI.statements_list;
      for(auto& bb_operation : bb_operations)
      {
         if(HLS->operations.find(bb_operation) != HLS->operations.end())
         {
            operations.insert(bb_operation);
         }
      }
      /// some simple checks to avoid waste of time
      unsigned minIIBC = 1;
      /// The controller of a pipelined function called in the loop body runs its stages in a cycle of II states and
      /// takes a new start only in the first one: a start II_loop cycles after the previous one, while that one is
      /// still running, would be out of phase. Either II_loop is a multiple of the II of the function, or the loop
      /// stalls the function in the cycles in excess: then the function gets a stall input (see StalledCycles).
      /// IIMultiple is the lcm of the II of the functions that the loop cannot stall.
      unsigned IIMultiple = 1;
      std::string IIMultipleReason;
      /// the operations of unbounded latency of the basic block, for which it can wait
      std::vector<OpGraph::vertex_descriptor> wait_ops;
      /// the units of the functions that the loop can stall in a pattern, with their II
      std::map<unsigned int, unsigned int> stallable_fu_types;
      /// why the loop cannot stall a function during its waits, for each unit of the functions it calls
      std::map<unsigned int, std::string> wait_unstallable;
      /// what is pipelined, for the messages
      const std::string body_kind = FB->is_function_pipelined() ? "function" : "loop";
      const auto body_name =
          body_kind + (FB->is_function_pipelined() ? " " + FB->CGetBehavioralHelper()->GetFunctionName() :
                                                     " (BB" + STR(BBI.block->number) + ")");
      if(isLPBB)
      {
         /// the pipelined functions called in the body (see PipelinedFunctionII) and the number of their calls
         struct pipelined_function_calls
         {
            unsigned int II = 0;
            unsigned int number = 0;
         };
         std::map<unsigned int, pipelined_function_calls> pipelined_calls;
         for(auto op : operations)
         {
            unsigned int fu_type = HLS->allocation_information->GetFuType(op);
            if(HLS->allocation_information->is_operation_bounded(op_graph, op, fu_type))
            {
               const auto II = HLS->allocation_information->get_initiation_time(fu_type, op);
               if(const auto phase_II = PipelinedFunctionII(op, fu_type); phase_II > 1u)
               {
                  auto& calls = pipelined_calls[fu_type];
                  calls.II = phase_II;
                  ++calls.number;
               }
               auto latency = II == 0 ? HLS->allocation_information->get_cycles(fu_type, op, op_graph) : II;
               minIIBC = std::max(minIIBC, latency);
               if(latency > 1)
               {
                  INDENT_OUT_MEX(
                      OUTPUT_LEVEL_MINIMUM, output_level,
                      "---  Minimum II=" + STR(latency) + " for (BB" + STR(BBI.block->number) +
                          ") due to multi-cycles operations: " + HLS->allocation_information->get_string_name(fu_type));
               }
            }
            else
            {
               wait_ops.push_back(op);
            }
         }
         /// A function that waits is unbounded for its callers, which start it again only when it is done: a call in
         /// its body cannot overlap the one of the previous start, only another call of the same function.
         const auto starts_overlap = !FB->is_function_pipelined() || wait_ops.empty();
         /// true when no II can be a multiple: IIMultiple would not fit its type
         auto IIMultiple_overflow = false;
         for(const auto& [fu_type, calls] : pipelined_calls)
         {
            const auto II = calls.II;
            if(!starts_overlap)
            {
               if(calls.number == 1)
               {
                  continue;
               }
               THROW_ERROR("Function pipelining not possible for " + body_name + ": the function calls " +
                           get_called_name(HLS, fu_type) + " (pipelined with II=" + STR(II) +
                           ") more than once and can wait for " +
                           get_called_name(HLS, HLS->allocation_information->GetFuType(wait_ops.front())) +
                           ", which would put the calls out of phase");
            }
            const auto function_reason = FB->is_function_pipelined() ?
                                             std::string("the caller is a pipelined function") :
                                         HLS->allocation_information->get_fu_name(fu_type).second == PROXY_LIBRARY ?
                                             std::string("it is shared with other callers through a proxy") :
                                             StallUnsupportedReason(CalledFunction(fu_type));
            if(!function_reason.empty())
            {
               wait_unstallable[fu_type] = function_reason;
            }
            /// with more calls per iteration their starts would need distinct slots in the cycles in which the
            /// function runs in a pattern; a stall during the waits freezes all of them
            const auto reason = !function_reason.empty() ? function_reason :
                                calls.number > 1         ? std::string("the loop calls it more than once") :
                                                           std::string();
            if(reason.empty())
            {
               stallable_fu_types[fu_type] = II;
            }
            else if(IIMultiple % II != 0)
            {
               const auto factor = II / std::gcd(IIMultiple, II);
               if(factor > std::numeric_limits<unsigned>::max() / IIMultiple)
               {
                  IIMultiple_overflow = true;
               }
               else
               {
                  IIMultiple *= factor;
               }
               IIMultipleReason += std::string(IIMultipleReason.empty() ? "" : ", ") + get_called_name(HLS, fu_type) +
                                   " (pipelined with II=" + STR(II) + ", which the loop cannot stall: " + reason + ")";
            }
         }
         /// The body cannot be pipelined with any II: an error when it was requested, otherwise the loop is not
         /// pipelined
         const auto not_possible = [&](const std::string& reason) {
            const auto message =
                (LPMode == bloc::PipelineMode::Fixed ?
                     "Loop pipelining with II=" + STR(userII) + " requested by the user" :
                     std::string(FB->is_function_pipelined() ? "Function pipelining" : "Loop pipelining")) +
                " not possible for " + body_name + ": the " + body_kind + " calls " + reason;
            if(LPMode != bloc::PipelineMode::None || FB->is_function_pipelined())
            {
               THROW_ERROR(message);
            }
            THROW_WARNING(message + ": the loop is not pipelined");
            isLPBB = false;
         };
         if(IIMultiple_overflow)
         {
            not_possible(IIMultipleReason +
                         ", and the II must be a multiple of all of them: the least common multiple is too large");
         }
         /// The calls of the next iterations overlap the ones of this iteration: a function shared through the proxies
         /// cannot be used by two calls of the body when one of them calls it in turn (see SharedFunctionsOverlap)
         if(isLPBB && starts_overlap)
         {
            std::map<std::string, std::string> users;
            std::set<std::string> in_callers;
            std::string overlap_reason;
            for(auto op : operations)
            {
               if(!(op_graph.CGetNodeInfo(op).node_type & TYPE_EXTERNAL))
               {
                  continue;
               }
               const auto called = op_graph.CGetNodeInfo(op).GetOperation();
               auto used = SharedFunctionsCalledBy(called);
               in_callers.insert(used.begin(), used.end());
               used.insert(called);
               const auto one_unit =
                   HLS->allocation_information->get_number_fu(HLS->allocation_information->GetFuType(op)) == 1;
               for(const auto& function : used)
               {
                  const auto [first_user, is_first] = users.emplace(function, called);
                  if(is_first || !in_callers.count(function) || !overlap_reason.empty() ||
                     (first_user->second == called && one_unit && IsPipelinedFunction(called)))
                  {
                     continue;
                  }
                  overlap_reason = first_user->second + " and " + called + ", which share " + function +
                                   " through a proxy, and their calls of it could overlap";
               }
            }
            if(!overlap_reason.empty())
            {
               not_possible(overlap_reason);
            }
         }
      }

      PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "performing scheduling of basic block " + STR(BBI.block->number));
      PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level,
                    "  .operations: " + STR(operations.size()) + " LPBB=" + (isLPBB ? "T" : "F"));
      if(isLPBB)
      {
         unsigned minII = minIIBC, maxII;
         std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>> toBeScheduled;
         auto doLP = false;
         doLP = compute_minmaxII(bb_operations, operations, ctrl_steps, BBI.block->number, minII, maxII, toBeScheduled);
         if(doLP && EndlessLPBB.count(vi) && !FB->is_function_pipelined())
         {
            THROW_ERROR("Loop pipelining" +
                        (LPMode == bloc::PipelineMode::Fixed ? " with II=" + STR(BBI.block->pipeline_conf.ii) : "") +
                        " requested by the user for loop (BB" + STR(BBI.block->number) +
                        ") not possible: the loop never exits");
         }
         /// false when minII >= maxII: pipelining cannot beat the plain schedule, which is kept
         if(!doLP && LPMode != bloc::PipelineMode::None && !FB->is_function_pipelined())
         {
            THROW_WARNING("Useless loop pipelining requested by the user for loop (BB" + STR(BBI.block->number) +
                          "): minII=" + STR(minII) + " >= maxII=" + STR(maxII) + ", the loop is not pipelined");
         }
         const auto IIMultipleError = [&](unsigned II) {
            return " the II must be a multiple of " + STR(IIMultiple) + " because the " + body_kind + " calls " +
                   IIMultipleReason + ", not " + STR(II);
         };
         /// The callers start a pipelined function every requested II cycles, so no other II is accepted
         const auto functionII = FB->is_function_pipelined() ? FB->get_initiation_time() : 0u;
         const auto function_II_error = [&](const std::string& reason) {
            THROW_ERROR("Function pipelining not possible with II=" + STR(functionII) + " for " + body_name + reason);
         };
         if(FB->is_function_pipelined())
         {
            if(functionII % IIMultiple != 0)
            {
               function_II_error(":" + IIMultipleError(functionII));
            }
            if(functionII < minII)
            {
               function_II_error(": minII=" + STR(minII));
            }
            if(functionII > maxII || (doLP && functionII == maxII))
            {
               function_II_error(": it is not below maxII=" + STR(maxII) +
                                 ", the cycles of the function scheduled alone");
            }
            minII = functionII;
         }
         auto clean_sched = [&]() {
            /// revert to the no solution case
            for(auto& op : operations)
            {
               HLS->Rsch->remove_sched(op);
            }
         };
         if(doLP)
         {
            doLP = false;
            CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned> tabu_table;
            /// schedule with exactly this II, retrying while the tabu table changes; on failure no operation is left
            /// scheduled
            const auto schedule_with_II = [&](unsigned II) {
               bool res_sched = false;
               do
               {
                  res_sched = exec<true>(operations, ctrl_steps, II, toBeScheduled, maxII, tabu_table);
                  if(!res_sched && !tabu_table.empty())
                  {
                     clean_sched();
                  }
               } while(!res_sched && !tabu_table.empty());
               if(!res_sched)
               {
                  clean_sched();
               }
               return res_sched;
            };
            /// why an II was rejected after its schedule was found. It is the last reason, kept also when the next IIs
            /// cannot be scheduled
            std::string wait_conflict;
            const auto try_II = [&](unsigned II) {
               PRINT_DBG_MEX(DEBUG_LEVEL_VERBOSE, debug_level, "  .trying II=" + STR(II));
               /// the functions whose II does not divide II are stalled
               stalled_fu_types.clear();
               for(const auto& [fu_type, function_II] : stallable_fu_types)
               {
                  if(II % function_II != 0)
                  {
                     stalled_fu_types[fu_type] = function_II;
                  }
               }
               if(!schedule_with_II(II))
               {
                  stalled_fu_types.clear();
                  return false;
               }
               if(FB->is_function_pipelined() && HLS->input_steps == 0 && minimum_slack() < pipelined_inputs_slack)
               {
                  /// The slack asks for registered inputs: schedule again, counting their step
                  HLS->input_steps = 1;
                  clean_sched();
                  if(!schedule_with_II(II))
                  {
                     return false;
                  }
               }
               INDENT_OUT_MEX(
                   OUTPUT_LEVEL_MINIMUM, output_level,
                   "---  II=" + STR(II) + " solution found" +
                       (FB->is_function_pipelined() ? "" : (" for loop (BB" + STR(BBI.block->number) + ")")));
               /// For each call of a pipelined function, the steps before which the loop freezes it: in the pattern,
               /// and in the waits that fall while the call is running. A call that is never frozen needs no stall; a
               /// function that the loop cannot stall must never be frozen while it runs.
               std::map<unsigned int, std::set<unsigned int>> function_steps;
               std::set<unsigned int> pattern_stalled, wait_stalled;
               for(const auto op : operations)
               {
                  const auto fu_type = HLS->Rfu->get_assign(op);
                  const auto function_II = PipelinedFunctionII(op, fu_type);
                  /// the only call of a function in a pipelined function that waits goes on during the wait, and its
                  /// result is kept in the capture queue; with style=stp the wait can freeze it (see below)
                  if(function_II <= 1u || (FB->is_function_pipelined() && !wait_ops.empty()))
                  {
                     continue;
                  }
                  const auto pattern_II = stalled_fu_types.count(fu_type) ? function_II : 0U;
                  std::set<unsigned int> pattern_steps, wait_steps;
                  FreezeSteps(op, fu_type, wait_ops, II, pattern_II, pattern_steps, wait_steps);
                  if(pattern_steps.empty() && wait_steps.empty())
                  {
                     continue;
                  }
                  const auto unstallable = wait_unstallable.find(fu_type);
                  if(unstallable != wait_unstallable.end())
                  {
                     wait_conflict = "the loop can wait while a call of " + get_called_name(HLS, fu_type) +
                                     " (pipelined with II=" + STR(function_II) +
                                     ", which the loop cannot stall: " + unstallable->second +
                                     ") is running, which would put the calls out of phase";
                     INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                                    "---  II=" + STR(II) + " rejected for loop (BB" + STR(BBI.block->number) +
                                        "): " + wait_conflict);
                     clean_sched();
                     stalled_fu_types.clear();
                     return false;
                  }
                  if(!pattern_steps.empty())
                  {
                     HLS->Rsch->AddStalledPipelinedCall(op, II, function_II);
                     pattern_stalled.insert(fu_type);
                  }
                  if(!wait_steps.empty())
                  {
                     wait_stalled.insert(fu_type);
                  }
                  auto& steps = function_steps[CalledFunction(fu_type)];
                  steps.insert(pattern_steps.begin(), pattern_steps.end());
                  steps.insert(wait_steps.begin(), wait_steps.end());
               }
               for(const auto fu_type : pattern_stalled)
               {
                  const auto function_II = stalled_fu_types.at(fu_type);
                  INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                                 "---  The loop (BB" + STR(BBI.block->number) + ") stalls " +
                                     HLS->allocation_information->get_fu_name(fu_type).first +
                                     " (pipelined with II=" + STR(function_II) + ") for " + STR(II % function_II) +
                                     " cycles out of every " + STR(II));
               }
               for(const auto fu_type : wait_stalled)
               {
                  INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                                 "---  The loop (BB" + STR(BBI.block->number) + ") stalls " +
                                     HLS->allocation_information->get_fu_name(fu_type).first +
                                     " while it waits for an operation of unbounded latency");
               }
               for(const auto& [called, steps] : function_steps)
               {
                  THROW_ASSERT(called, "unexpected stalled unit");
                  if(HLSMgr->GetFunctionBehavior(called)->request_pipeline_stall_port(steps))
                  {
                     INDENT_OUT_MEX(
                         OUTPUT_LEVEL_MINIMUM, output_level,
                         "---  " + HLSMgr->CGetFunctionBehavior(called)->CGetBehavioralHelper()->GetFunctionName() +
                             " is synthesized again with a stall input");
                     stall_requests.insert(called);
                  }
               }
               stalled_fu_types.clear();
               HLS->Rsch->AddLoopPipelinedInfor(BBI.block->number, II);
               return true;
            };
            if(LPMode == bloc::PipelineMode::Fixed)
            {
               if(userII % IIMultiple != 0)
               {
                  THROW_ERROR("Loop pipelining with II=" + STR(userII) + " requested by the user for loop (BB" +
                              STR(BBI.block->number) + ") not possible:" + IIMultipleError(userII));
               }
               if(userII < minII)
               {
                  THROW_ERROR("Loop pipelining with II=" + STR(userII) + " requested by the user for loop (BB" +
                              STR(BBI.block->number) + ") not possible: minII=" + STR(minII));
               }
               if(userII >= maxII)
               {
                  /// the non-pipelined schedule starts an iteration every maxII cycles: II >= maxII gives hardware
                  /// that is no faster than without the pragma
                  THROW_ERROR("Loop pipelining with II=" + STR(userII) + " requested by the user for loop (BB" +
                              STR(BBI.block->number) +
                              ") is not faster than the non-pipelined schedule (maxII=" + STR(maxII) + ")");
               }
               doLP = try_II(userII);
               if(!doLP)
               {
                  THROW_ERROR("Loop pipelining with II=" + STR(userII) + " requested by the user for loop (BB" +
                              STR(BBI.block->number) + ") not possible" +
                              (wait_conflict.empty() ? std::string() : ": " + wait_conflict));
               }
            }
            else
            {
               /// for a function the first II is the requested one: the others are tried only to name one that works
               unsigned II = minII;
               for(; II < maxII && !doLP; ++II)
               {
                  if(II % IIMultiple != 0)
                  {
                     INDENT_OUT_MEX(OUTPUT_LEVEL_VERY_PEDANTIC, output_level,
                                    "---  II=" + STR(II) + " skipped for loop (BB" + STR(BBI.block->number) +
                                        "):" + IIMultipleError(II));
                     continue;
                  }
                  doLP = try_II(II);
               }
               if(FB->is_function_pipelined() && (!doLP || II - 1u != functionII))
               {
                  function_II_error(doLP ? ": the first II that can be scheduled is " + STR(II - 1u) :
                                           ": no II below maxII=" + STR(maxII) + " can be scheduled");
               }
            }
            if(!doLP)
            {
               if(LPMode == bloc::PipelineMode::Auto)
               {
                  THROW_ERROR("Loop pipelining not possible for loop (BB" + STR(BBI.block->number) + ")" +
                              (IIMultiple > 1 ? ": only multiples of " + STR(IIMultiple) +
                                                    " were tried, because the "
                                                    "loop calls " +
                                                    IIMultipleReason :
                                                std::string()) +
                              (wait_conflict.empty() ? std::string() : "; " + wait_conflict));
               }
               INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                              "---  Loop pipelining not possible for loop (BB" + STR(BBI.block->number) + ")");
               exec<false>(operations, ctrl_steps, 0, emptyVector, 0, tabu_table_dummy);
            }
         }
         else if(FB->is_function_pipelined())
         {
            clean_sched();
            exec<false>(operations, ctrl_steps, 0, emptyVector, 0, tabu_table_dummy);
            FB->disable_function_pipelining();
            HLS->input_steps = 0;
            THROW_WARNING("Disabled function pipelining: minII=" + STR(minII) + " >= maxII=" + STR(maxII) +
                          ", pipelining cannot beat the plain schedule");
         }
      }
      else
      {
         exec<false>(operations, ctrl_steps, 0, emptyVector, 0, tabu_table_dummy);
      }

      if(!HLS->Rsch->IsLoopPipelined(BBI.block->number) || (FB->is_function_pipelined() && FB->is_stp()))
      {
         /// outside loop pipelining, and in a function pipelined with style=stp, the wait states freeze the functions
         /// with a stall input too, while their calls run: they must know the steps. The calls of a pipelined function
         /// that waits do not overlap, so they count as outside a loop
         std::vector<OpGraph::vertex_descriptor> bb_wait_ops;
         for(const auto op : operations)
         {
            if(!HLS->allocation_information->is_operation_bounded(op_graph, op, HLS->Rfu->get_assign(op)))
            {
               bb_wait_ops.push_back(op);
            }
         }
         for(const auto op : operations)
         {
            const auto fu_type = HLS->Rfu->get_assign(op);
            if(bb_wait_ops.empty() || PipelinedFunctionII(op, fu_type) <= 1u)
            {
               continue;
            }
            const auto called = CalledFunction(fu_type);
            if(!called || !HLSMgr->CGetFunctionBehavior(called)->has_pipeline_stall_port())
            {
               continue;
            }
            std::set<unsigned int> pattern_steps, wait_steps;
            FreezeSteps(op, fu_type, bb_wait_ops, 0, 0, pattern_steps, wait_steps);
            if(!wait_steps.empty() && HLSMgr->GetFunctionBehavior(called)->request_pipeline_stall_port(wait_steps))
            {
               stall_requests.insert(called);
            }
         }
      }

      ctrl_steps = HLS->Rsch->get_csteps();
      if(parameters->getOption<bool>(OPT_print_dot))
      {
         auto subgraph =
             FB->GetOpGraph(FunctionBehavior::FSDG,
                            CustomUnorderedSet<OpGraph::vertex_descriptor>(operations.begin(), operations.end()));
         HLS->Rsch->writeDot(FB->GetDotPath() /
                                 ("HLS_scheduling_BB" + STR(bbg.CGetNodeInfo(vi).block->number) + ".dot"),
                             subgraph, operations);
      }
   }

   const auto min_slack = minimum_slack();
   HLS->allocation_information->setMinimumSlack(min_slack);
   if(!FB->is_function_pipelined())
   {
      HLS->registered_inputs = min_slack < RegisteredInputsSlack();
   }
   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "---Number of control steps: " + STR(ctrl_steps));

   if(output_level >= OUTPUT_LEVEL_VERY_PEDANTIC)
   {
      HLS->Rsch->print(HLS->Rfu);
   }

   double maxFrequency = 1000.0 / (HLS->HLS_C->get_clock_period() - HLS->allocation_information->getMinimumSlack());
   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                  "---Minimum slack: " + STR(HLS->allocation_information->getMinimumSlack()));
   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "---Estimated max frequency (MHz): " + STR(maxFrequency));

   INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "<--");
   if(output_level >= OUTPUT_LEVEL_MINIMUM && output_level <= OUTPUT_LEVEL_PEDANTIC)
   {
      STOP_TIME(step_time);
   }
   if(output_level >= OUTPUT_LEVEL_MINIMUM && output_level <= OUTPUT_LEVEL_PEDANTIC)
   {
      INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level,
                     "---Time to perform scheduling: " + print_cpu_time(step_time) + " seconds");
   }
   if(output_level <= OUTPUT_LEVEL_PEDANTIC)
   {
      INDENT_OUT_MEX(OUTPUT_LEVEL_MINIMUM, output_level, "");
   }

   if(parameters->getOption<bool>(OPT_print_dot))
   {
      HLS->Rsch->writeDot(FB->GetDotPath() / "HLS_scheduling.dot");
   }
   if(debug_level >= DEBUG_LEVEL_VERBOSE)
   {
      const auto function_name = FB->CGetBehavioralHelper()->GetFunctionName();
      xml_document document;
      xml_element* nodeRoot = document.create_root_node("hls");
      HLS->xwrite(nodeRoot, FB->GetOpGraph(FunctionBehavior::FDFG));
      document.write_to_file_formatted(function_name + "_scheduling.xml");
   }
   return DesignFlowStep_Status::SUCCESS;
}

bool parametric_list_based::store_in_chaining_with_load_in(
    const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, unsigned int current_vertex_cstep,
    OpGraph::vertex_descriptor v)
{
   const auto& op_info = flow_graph.CGetNodeInfo(v);
   const auto operation = op_info.GetOperation();
   bool is_load_store = op_info.node_type & (TYPE_LOAD | TYPE_STORE);
   if(!is_load_store)
   {
      return false;
   }
   std::queue<OpGraph::vertex_descriptor> fifo;
   for(const auto eo : flow_graph.in_edges(v))
   {
      auto s = flow_graph.source(eo);
      if(operations.find(s) != operations.end())
      {
         fifo.push(s);
      }
   }
   while(!fifo.empty())
   {
      auto current_op = fifo.front();
      fifo.pop();
      if(current_vertex_cstep == static_cast<unsigned int>(floor(ending_time.find(current_op)->second / clock_cycle)))
      {
         if(flow_graph.CGetNodeInfo(current_op).node_type & (TYPE_LOAD | TYPE_STORE))
         {
            return true;
         }
         for(const auto eo : flow_graph.in_edges(current_op))
         {
            auto s = flow_graph.source(eo);
            if(operations.find(s) != operations.end())
            {
               fifo.push(s);
            }
         }
      }
   }
   return false;
}

bool parametric_list_based::store_in_chaining_with_load_out(
    const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, unsigned int current_vertex_cstep,
    OpGraph::vertex_descriptor v)
{
   const auto& op_info = flow_graph.CGetNodeInfo(v);
   const auto operation = op_info.GetOperation();
   bool is_load_store = op_info.node_type & (TYPE_LOAD | TYPE_STORE);
   if(not is_load_store)
   {
      return false;
   }
   std::queue<OpGraph::vertex_descriptor> fifo;
   for(const auto eo : flow_graph.out_edges(v))
   {
      auto s = flow_graph.source(eo);
      if(operations.find(s) != operations.end())
      {
         fifo.push(s);
      }
   }
   while(!fifo.empty())
   {
      auto current_op = fifo.front();
      fifo.pop();
      if(current_vertex_cstep == static_cast<unsigned int>(floor(starting_time(current_op) / clock_cycle)))
      {
         if(flow_graph.CGetNodeInfo(current_op).node_type & (TYPE_LOAD | TYPE_STORE))
         {
            return true;
         }
         for(const auto eo : flow_graph.out_edges(current_op))
         {
            auto s = flow_graph.source(eo);
            if(operations.find(s) != operations.end())
            {
               fifo.push(s);
            }
         }
      }
   }
   return false;
}

#define REMOVE_DIRECT_TO_INDIRECT 1
bool parametric_list_based::check_non_direct_operation_chaining(
    const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, OpGraph::vertex_descriptor current_v,
    unsigned int v_fu_type, const unsigned int cs, const Schedule& schedule, fu_bindingRef res_binding) const
{
   bool v_is_indirect =
       REMOVE_DIRECT_TO_INDIRECT && HLS->allocation_information->is_indirect_access_memory_unit(v_fu_type);
   bool v_is_one_cycle_direct_access =
       (HLS->allocation_information->is_one_cycle_direct_access_memory_unit(v_fu_type) &&
        (!HLS->allocation_information->is_readonly_memory_unit(v_fu_type) ||
         (!HLS->Param->isOption(OPT_rom_duplication) || !parameters->getOption<bool>(OPT_rom_duplication)))) &&
       HLSMgr->Rmem->get_maximum_references(HLS->allocation_information->is_memory_unit(v_fu_type) ?
                                                HLS->allocation_information->get_memory_var(v_fu_type) :
                                                HLS->allocation_information->get_proxy_memory_var(v_fu_type)) >
           HLS->allocation_information->get_number_channels(v_fu_type);

   /// Set of already analyzed operations
   CustomUnorderedSet<OpGraph::vertex_descriptor> already_analyzed_operations;

   /// compute the set of operations on the control step frontier
   OpVertexSet to_be_analyzed(&flow_graph.GetGraphsCollection());
   for(const auto ie : flow_graph.in_edges(current_v))
   {
      auto v = flow_graph.source(ie);
      if(operations.find(v) != operations.end())
      {
         to_be_analyzed.insert(v);
      }
   }
   while(!to_be_analyzed.empty())
   {
      auto current_op = *(to_be_analyzed.begin());
      to_be_analyzed.erase(to_be_analyzed.begin());
      already_analyzed_operations.insert(current_op);
      if(cs == schedule.get_cstep_end(current_op).second)
      {
         unsigned int from_fu_type = res_binding->get_assign(current_op);
         if((flow_graph.CGetNodeInfo(current_op).node_type & TYPE_LOAD) &&
            (v_is_indirect or
             (v_is_one_cycle_direct_access &&
              HLS->allocation_information->is_one_cycle_direct_access_memory_unit(from_fu_type)) or
             HLS->allocation_information->is_indirect_access_memory_unit(from_fu_type)))
         {
            return true;
         }
         for(const auto ie : flow_graph.in_edges(current_op))
         {
            const auto source = flow_graph.source(ie);
            if(operations.find(source) != operations.end() &&
               already_analyzed_operations.find(source) == already_analyzed_operations.end())
            {
               to_be_analyzed.insert(source);
            }
         }
      }
   }
   return false;
}

bool parametric_list_based::check_direct_operation_chaining(
    const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, OpGraph::vertex_descriptor current_v,
    const unsigned int cs, const Schedule& schedule, fu_bindingRef res_binding) const
{
   /// compute the set of operations on the control step frontier
   std::queue<OpGraph::vertex_descriptor> fifo;
   for(const auto eo : flow_graph.in_edges(current_v))
   {
      auto v = flow_graph.source(eo);
      if(operations.find(v) != operations.end())
      {
         fifo.push(v);
      }
   }
   while(!fifo.empty())
   {
      auto current_op = fifo.front();
      fifo.pop();
      if(cs == schedule.get_cstep_end(current_op).second)
      {
         unsigned int from_fu_type = res_binding->get_assign(current_op);
         if((flow_graph.CGetNodeInfo(current_op).node_type & TYPE_LOAD) &&
            HLS->allocation_information->is_direct_access_memory_unit(from_fu_type))
         {
            return true;
         }
         for(const auto eo : flow_graph.in_edges(current_op))
         {
            auto v = flow_graph.source(eo);
            if(operations.find(v) != operations.end())
            {
               fifo.push(v);
            }
         }
      }
   }
   return false;
}

bool parametric_list_based::check_LOAD_chaining(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                                                OpGraph::vertex_descriptor current_v, const unsigned int cs,
                                                const Schedule& schedule) const
{
   /// compute the set of operations on the control step frontier
   std::queue<OpGraph::vertex_descriptor> fifo;
   for(const auto eo : flow_graph.in_edges(current_v))
   {
      auto v = flow_graph.source(eo);
      if(operations.find(v) != operations.end())
      {
         fifo.push(v);
      }
   }
   while(!fifo.empty())
   {
      auto current_op = fifo.front();
      fifo.pop();
      if(cs == schedule.get_cstep_end(current_op).second)
      {
         if(flow_graph.CGetNodeInfo(current_op).node_type & TYPE_LOAD)
         {
            return true;
         }
         for(const auto eo : flow_graph.in_edges(current_op))
         {
            auto v = flow_graph.source(eo);
            if(operations.find(v) != operations.end())
            {
               fifo.push(v);
            }
         }
      }
   }
   return false;
}

HLS_step::HLSRelationships
parametric_list_based::ComputeHLSRelationships(const DesignFlowStep::RelationshipType relationship_type) const
{
   HLSRelationships ret = SchedulingStep::ComputeHLSRelationships(relationship_type);
   switch(relationship_type)
   {
      case(DEPENDENCE_RELATIONSHIP):
      {
         if(parameters->getOption<HLSFlowStep_Type>(OPT_scheduling_algorithm) == HLSFlowStep_Type::SDC_SCHEDULING)
         {
            ret.insert(std::make_tuple(HLSFlowStep_Type::SDC_SCHEDULING, HLSFlowStepSpecializationConstRef(),
                                       HLSFlowStep_Relationship::SAME_FUNCTION));
         }
         ret.insert(std::make_tuple(HLSFlowStep_Type::DOMINATOR_ALLOCATION, HLSFlowStepSpecializationConstRef(),
                                    HLSFlowStep_Relationship::WHOLE_APPLICATION));
         break;
      }
      case(INVALIDATION_RELATIONSHIP):
      {
         break;
      }
      case(PRECEDENCE_RELATIONSHIP):
      {
         break;
      }
      default:
         THROW_UNREACHABLE("");
   }
   return ret;
}
