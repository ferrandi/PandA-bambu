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
 * @file parametric_list_based.hpp
 * @brief Class definition of the list_based structure.
 *
 * This file defines the class performing the list_based scheduling.
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 * @author Marco Lattuada <lattuada@elet.polimi.it>
 *
 */

#ifndef PARAMETRIC_LIST_BASED_HPP
#define PARAMETRIC_LIST_BASED_HPP

#include <iosfwd>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "SchedulingStep.hpp"
#include "Vertex.hpp"
#include "custom_map.hpp"
#include "custom_set.hpp"
#include "hash_helper.hpp"
#include "op_graph.hpp"
#include "priority.hpp"
#include "refcount.hpp"

class AllocationInformation;
class resource_ordering_functor;
class Schedule;
REF_FORWARD_DECL(fu_binding);
REF_FORWARD_DECL(hls);

/**
 * The steps where the producer of a PHI of a pipelined loop may end, so that FSMInfo::GetStepPhiIn/Out give the PHI
 * the value of the previous iteration; steps are counted from the first step of the loop body
 */
struct PhiFeedbackWindow
{
   /// the first step, included: the step of the PHI when it is on a stage boundary, the next boundary otherwise
   unsigned first;

   /// the last step, included: the step before the PHI of the next iteration
   unsigned last;

   /**
    * Constructor
    * @param phi_step is the step of the PHI
    * @param ii is the initiation interval, greater than zero
    */
   constexpr PhiFeedbackWindow(unsigned phi_step, unsigned ii)
       : first(phi_step % ii == 0 ? phi_step : (phi_step / ii + 1) * ii), last(phi_step + ii - 1)
   {
   }

   /// @return true when a producer that ends at step end gives the PHI an older copy
   constexpr bool tooEarly(unsigned end) const
   {
      return end < first;
   }

   /// @return true when a producer that ends at step end is not ready for the PHI of the next iteration
   constexpr bool tooLate(unsigned end) const
   {
      return end > last;
   }
};

/// Sorter for connection
struct PrioritySorter
{
   /// The priority
   refcount<priority_data<int>> priority;

   /// The operation graph
   const OpGraph& op_graph;

   /**
    * Constructor
    * @param priority is the priority associated with each vertex
    * @param op_graph is the operation graph
    */
   PrioritySorter(const refcount<priority_data<int>> priority, const OpGraph& op_graph);

   /**
    * Compare position of two vertices
    * @param x is the first vertex
    * @param y is the second vertex
    * @return true if index of x is less than y
    */
   bool operator()(OpGraph::vertex_descriptor x, OpGraph::vertex_descriptor y) const;
};

using PriorityQueues = std::vector<std::set<OpGraph::vertex_descriptor, PrioritySorter>>;

enum class ParametricListBased_Metric
{
   DYNAMIC_MOBILITY = 0,
   STATIC_FIXED,
   STATIC_MOBILITY
};

/**
 * Information about specialization of parametric list based step
 */
class ParametricListBasedSpecialization : public HLSFlowStepSpecialization
{
 public:
   /// The metric used in list based
   const ParametricListBased_Metric parametric_list_based_metric;

   /**
    * Constructor
    * @param parametric_list_based_metric is the metric used in list based
    */
   explicit ParametricListBasedSpecialization(const ParametricListBased_Metric parametric_list_based_metric);

   std::string GetName() const override;

   context_t GetSignatureContext() const override;
};

/**
 * Class managing list based scheduling algorithms.
 */
class parametric_list_based : public SchedulingStep
{
 private:
   static const double EPSILON;

   void compute_exec_stage_time(const unsigned int fu_type, double& stage_period, const unsigned int cs,
                                const OpGraph& op_graph, OpGraph::vertex_descriptor v, double& op_execution_time,
                                double& phi_extra_time, double current_starting_time, double setup_hold_time);

   unsigned computeLatestStep(unsigned cs_vertex, const OpGraph& opDFG, OpGraph::vertex_descriptor first_vertex,
                              const OpVertexSet& Operations, Schedule& schedule, unsigned int level,
                              std::list<OpGraph::vertex_descriptor>& phi_list, double connectionOffset,
                              const CustomUnorderedSet<OpGraph::vertex_descriptor>& feedback_last_vertices,
                              bool& moved_feedback_last_vertex);

   /**
    * Move an operation that ends in the step it starts to a later step, with its starting and ending times
    * @param schedule is the schedule to change
    * @param op is the operation to move
    * @param cs is the new step; nothing changes when it is not after the current one
    * @param feedback_last_vertices are the producers of the values carried to the next iteration
    * @param moved_feedback_last_vertex is set when op is one of them
    */
   void move_later(Schedule& schedule, OpGraph::vertex_descriptor op, unsigned int cs,
                   const CustomUnorderedSet<OpGraph::vertex_descriptor>& feedback_last_vertices,
                   bool& moved_feedback_last_vertex) const;

   /// The used metric
   const ParametricListBased_Metric parametric_list_based_metric;

   /// The dependence graph
   OpGraph flow_graph;

   /// The dependence graph with feedbacks
   OpGraph flow_graph_with_feedbacks;

   /// The starting time given the scheduling (used for chaining)
   vertex2float<> starting_time;

   /// The ending time given the scheduling (used for chaining)
   OpVertexMap<double> ending_time;

   /// The clock cycle
   double clock_cycle;

   /// memoization table used for connection estimation
   CustomUnorderedMapUnstable<std::pair<OpGraph::vertex_descriptor, unsigned int>, bool> is_complex;

   /// reachable proxy from a given function
   std::map<std::string, std::set<std::string>> reachable_proxy_functions;

   /**
    * Given the control step in which an operation is scheduled, compute the exact starting and ending time of an
    * operation
    * @param operations is the set of operations considered for chaining
    * @param v is the vertex of the operation
    * @param fu_type is the functional unit type
    * @param cs is the control step
    * @param current_starting_time is where starting_time will be stored
    * @param current_ending_time is where ending_time will be stored
    * @param stage_period is the minimum period of the pipelined unit fu_type
    * @param cannot_be_chained is set when chaining is forbidden
    * @param res_binding contains the binding information in use
    * @param schedule is the scheduling state used for chaining lookups
    * @param phi_extra_time captures extra latency introduced by phi nodes
    * @param setup_hold_time is the timing budget reserved for setup/hold constraints
    */
   void compute_starting_ending_time_asap(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                                          OpGraph::vertex_descriptor v, const unsigned int fu_type,
                                          const unsigned int cs, double& current_starting_time,
                                          double& current_ending_time, double& stage_period, bool& cannot_be_chained,
                                          fu_bindingRef res_binding, const Schedule& schedule, double& phi_extra_time,
                                          double setup_hold_time);

   /**
    * Update the resource map
    * @param used_resources records how many units of each type are consumed
    * @param fu_type is the functional unit type on which operation is scheduled
    * @return true if the assignment is feasible
    */
   bool BB_update_resources_use(unsigned int& used_resources, const unsigned int fu_type) const;

   /**
    * The initiation interval of op when it is a call, direct or through a proxy, to a function pipelined by bambu with
    * an initiation interval above 1, 0 otherwise. The controller of such a function runs its stages in a cycle of II
    * states and takes a new start only in the first one, so its calls must start at a multiple of II cycles from the
    * calls still running:
    * - outside pipelined loops, a call is delayed to the next cycle in phase with the running calls of the function;
    * - in a pipelined loop, all the calls of one function start at the same cycle modulo its II. A loop whose II is a
    *   multiple of the II of the function calls it as it is;
    * - a loop whose II is not a multiple stalls the function in the cycles in excess (see StalledCycles). The loop
    *   cannot do it when it has more than one call of the function per iteration, when the function is shared through a
    *   proxy, or when StallUnsupportedReason gives a reason: then only the multiples of the II of the function are
    *   possible (of the least common multiple, with several of these functions). Without a pragma, or with the bare
    *   one, the other loop IIs are skipped; an explicit II=N that is not a multiple is an error;
    * - a loop that waits for an operation of unbounded latency (a call of a function whose latency is not fixed, a
    *   channel access) while a call is running stalls the function during the wait: otherwise the calls in the pipeline
    *   would go on, and the next call would start out of phase. When the loop cannot stall the function, the loop II
    *   whose schedule has such a wait is rejected. A wait that falls when no call is running needs no stall;
    * - a pipelined function cannot stall the functions that it calls: its II must be a multiple of theirs. When it can
    *   wait, it is started again only when it is done: with one call of a function its II can be any, with two or more
    *   calls of the same function it is an error;
    * - a pipelined function whose II cannot be scheduled is an error, not a function with a larger II: its callers are
    *   scheduled with the requested one.
    * The caller holds the operands of a call for the II cycles in which the function reads them (the INPUT_HOLD cells
    * of mux_connection_binding), so a call may start in any cycle of a stage of the loop.
    *
    * A function gets the stall input only when a schedule freezes a running call. The scheduling records the steps of
    * the call before which the caller may freeze it (FreezeSteps, FunctionBehavior::request_pipeline_stall_port), and
    * invalidates the HLS of the function: it is synthesized again with stall_port, and then its callers. The stall
    * holds the state and the stages of the controller and suppresses the register writes, the memory requests and the
    * starts (fsm_controller and the HDL writers). The results that can arrive while the function is frozen are kept in
    * a queue, and the unit gets its stall selector (mux_connection_binding).
    * The timing estimates do not include the path of the stall: from the state of the caller, through stall_port, to
    * the next state, the register enables and the memory requests of the function. With a tight clock the slack of a
    * large function that gets the stall input can be lower than the estimated one.
    *
    * Tests: loop_pipeline_pipelined_callee.cpp in bambu_specific_test5.
    */
   unsigned int PipelinedFunctionII(OpGraph::vertex_descriptor op, unsigned int fu_type) const;

   /// True when name is a function with a body that bambu pipelines
   bool IsPipelinedFunction(const std::string& name) const;

   /// The functions shared through the proxies that caller calls in turn, directly or not. Only the functions with a
   /// body: the units of the interfaces (channels, buses) are shared in the same way, but they are single operations
   std::set<std::string> SharedFunctionsCalledBy(const std::string& caller) const;

   /**
    * Check if a call can overlap, in a function shared through the proxies, the calls still running. The function has
    * one unit for all its callers. When a running call, or the new one, calls it in turn, the cycles in which it does
    * are not known here: the two calls could start it in the same cycle, out of phase when its II is above 1, or while
    * it is still running when it is not pipelined. The new call must wait for the end of the running ones. It does not
    * have to wait for:
    * - a direct call, when it is a direct call too: the use of the unit and the phase already keep them apart;
    * - a direct call of a function with II=1, which has already read its operands;
    * - a call of the same pipelined caller, when the caller has one unit, or II=1: its own schedule already keeps apart
    *   the starts made by its overlapped calls.
    * In the body of a pipelined loop, or of a pipelined function, the calls of different iterations overlap too: such a
    * loop is not pipelined, and with a pragma, or for a function, it is an error.
    * @param called is the function called by the new call
    * @param op is the new call
    * @param fu_type is its functional unit type
    * @param shared_in_callers are the shared functions that the running calls call in turn, with the functions that
    * call them
    * @param shared_direct are the functions that are called directly by the running calls: those that are not pipelined
    * and those pipelined with an II above 1
    *
    * Tests: function_pipeline_phase.cpp in bambu_specific_test5.
    */
   bool SharedFunctionsOverlap(const std::string& called, OpGraph::vertex_descriptor op, unsigned int fu_type,
                               const std::map<std::string, std::set<std::string>>& shared_in_callers,
                               const std::set<std::string>& shared_direct) const;

   /// II of the pipelined loop being scheduled (0 outside loop pipelining)
   unsigned int current_LP_II;

   /// units running a call of a pipelined function that the loop being scheduled stalls, with the II of the function:
   /// the II of the loop is not a multiple of it
   std::map<unsigned int, unsigned int> stalled_fu_types;

   /// functions that get a stall input because of this schedule: their HLS steps are executed again
   CustomOrderedSet<unsigned int> stall_requests;

   /**
    * The latency of a call on fu_type when the loop being scheduled stalls the function. Out of every current_LP_II
    * cycles, the function runs k*II cycles (k = floor(current_LP_II/II)) and is frozen in the others.
    * @param fu_type is the unit of the call
    * @param cycles is the latency of the function
    * @return the latency of the call
    */
   unsigned int StalledCycles(unsigned int fu_type, unsigned int cycles) const;

   /**
    * The steps of a call of a pipelined function before which the caller may freeze the function, once the basic
    * block of the call is scheduled. Step 0 is the start of the call; only steps of a call still running count.
    * @param call is the call
    * @param fu_type is its unit
    * @param wait_ops are the operations of unbounded latency of the basic block: the caller waits for them in a wait
    * state after the step in which they start
    * @param loop_II is the II of the loop (0 outside loop pipelining)
    * @param pattern_II is the II of the function when the loop stalls it in a pattern (0 otherwise)
    * @param pattern_steps gets the steps of the pattern
    * @param wait_steps gets the steps of the waits
    */
   void FreezeSteps(OpGraph::vertex_descriptor call, unsigned int fu_type,
                    const std::vector<OpGraph::vertex_descriptor>& wait_ops, unsigned int loop_II,
                    unsigned int pattern_II, std::set<unsigned int>& pattern_steps,
                    std::set<unsigned int>& wait_steps) const;

   /**
    * @return the function implemented by fu_type, when it is a function synthesized by bambu, 0 otherwise
    */
   unsigned int CalledFunction(unsigned int fu_type) const;

   /**
    * @return why a pipelined loop cannot stall the pipelined function function_id, empty when it can
    */
   std::string StallUnsupportedReason(unsigned int function_id) const;

   /**
    * Decide whether the inputs of the function are registered: they are when the minimum slack of its schedule is below
    * the returned value. Everything but the slack is known before the scheduling: only when many call sites share the
    * function the slack matters, because their multiplexers must fit in it.
    * - A function that is not pipelined gets one more state before its first block (HLS->registered_inputs).
    * - A pipelined function gets one step before its first operation (HLS->input_steps). Its latency must stay a
    *   multiple of its II, because the controller asserts done in the last of its II states and takes the next start in
    *   the first one: the return is therefore scheduled counting this step too. The step takes one of those the return
    *   would wait anyway, and only when there is none the latency grows, by II. All the operations start one step
    *   later, so the resources they share and the phases of the calls of pipelined functions do not change.
    * It also sets HLS->call_sites_number when it counts the call sites.
    * @return the maximum double when the inputs are always registered, 0 when they never are
    */
   double RegisteredInputsSlack() const;

   /// What the memory accesses of a function share with those of the functions it calls: the memory bus, and the ports
   /// of each memory that more functions access directly, through a proxy (its resource is the id of the variable)
   static constexpr unsigned int MEMORY_BUS = 0U;
   /// The resource of the accesses that are not known: it may be any of them
   static constexpr unsigned int ANY_BUS_RESOURCE = std::numeric_limits<unsigned int>::max();

   /// An access to memory: its cycle, counted from the start of the operation, and the resource it uses
   using bus_access = std::pair<unsigned int, unsigned int>;

   /**
    * The accesses that the call op may do to the resources shared with the memory operations of this function: those of
    * PipelinedFunctionBusSteps, delayed when the current loop stalls the function (see StalledCycles), or any access in
    * every cycle of the latency when they are not known. An unbounded call may access memory only in the cycle of its
    * start and in the wait that follows, in which this function does not start other operations.
    * The cycles are those of a call that runs without waits: when this function waits for another operation and the
    * call goes on, exec keeps the resource busy from the start of the call.
    * @param op is a call to a function that accesses memory
    * @param fu_type is the functional unit of op
    */
   std::set<bus_access> CallBusCycles(OpGraph::vertex_descriptor op, unsigned int fu_type) const;

   /**
    * The accesses of a pipelined function: those of its memory operations and of its calls that access memory (of a
    * call to another pipelined function, only the accesses of that one)
    * @param called_id is the function
    * @param latency is the latency of the function
    * @param steps is where the accesses are added, with their steps counted from the start of the call
    * @return false when the function is not pipelined, or its steps are not known
    */
   bool PipelinedFunctionBusSteps(unsigned int called_id, unsigned int latency, std::set<bus_access>& steps) const;

   /**
    * The accesses of a memory operation
    * @param allocation_information is the one of the function that contains the operation
    * @param node_type is the type of the operation
    * @param fu_type is its functional unit
    */
   std::set<bus_access> MemoryOperationBusCycles(const AllocationInformation& allocation_information,
                                                 unsigned int node_type, unsigned int fu_type) const;

   /**
    * Return true when the memory controllers register their requests, which then reach the memory bus one cycle after
    * the step of the memory operation
    */
   bool RegistersBusRequests() const;

   /**
    * The shared resources used by a memory unit: none for a memory that only the function containing it accesses
    */
   std::set<unsigned int> BusResources(const AllocationInformation& allocation_information, unsigned int fu_type) const;

   /// The accesses of the calls run by each functional unit, before any stall
   mutable std::map<unsigned int, std::set<bus_access>> call_bus_steps;

   /**
    * Adds the vertex v to the priority queues
    * @param priority_queue stores ready operations ordered by priority
    * @param ready_resources is the set of resources which have at least one ready operation
    * @param v is the vertex.
    */
   void add_to_priority_queues(PriorityQueues& priority_queue,
                               std::set<unsigned int, resource_ordering_functor>& ready_resources,
                               OpGraph::vertex_descriptor v) const;

   /**
    * @brief store_in_chaining_with_load checks if a store is chained with a load operation or vice versa
    * @param operations is the set of operations considered for chaining
    * @param current_vertex_cstep control step of vertex v
    * @param v vertex considered
    * @return true in case vertex v is a store or a load operation and it is chained with a load or store operation
    */
   bool store_in_chaining_with_load_in(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                                       unsigned int current_vertex_cstep, OpGraph::vertex_descriptor v);
   bool store_in_chaining_with_load_out(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                                        unsigned int current_vertex_cstep, OpGraph::vertex_descriptor v);

   bool check_non_direct_operation_chaining(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                                            OpGraph::vertex_descriptor current_v, unsigned int v_fu_type,
                                            const unsigned int cs, const Schedule& schedule,
                                            fu_bindingRef res_binding) const;

   bool check_direct_operation_chaining(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                                        OpGraph::vertex_descriptor current_v, const unsigned int cs,
                                        const Schedule& schedule, fu_bindingRef res_binding) const;

   bool check_LOAD_chaining(const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations,
                            OpGraph::vertex_descriptor current_v, const unsigned int cs,
                            const Schedule& schedule) const;

   void CheckSchedulabilityConditions(
       const CustomUnorderedSet<OpGraph::vertex_descriptor>& operations, OpGraph::vertex_descriptor& current_vertex,
       unsigned int current_cycle, double& current_starting_time, double& current_ending_time,
       double& current_stage_period, double current_cycle_starting_time, double current_cycle_ending_time,
       double setup_hold_time, double& phi_extra_time, double scheduling_mux_margins, bool unbounded,
       bool unbounded_chaining, bool unbounded_Functions, bool LoadStoreOp,
       const std::set<std::string>& proxy_functions_used, bool cstep_has_RET_conflict, unsigned int fu_type,
       const vertex2obj<unsigned int>& current_ASAP, const fu_bindingRef res_binding, Schedule& schedule,
       bool& predecessorsCond, bool& pipeliningCond, bool& cannotBeChained0, bool& chainingRetCond,
       bool& cannotBeChained1, bool& asyncCond, bool& cannotBeChained2, bool& cannotBeChained3, bool& MultiCond0,
       bool& MultiCond1, bool& LoadStoreFunctionConflict, bool& FunctionLoadStoreConflict, bool& proxyFunCond,
       bool unbounded_RW, bool seeMulticycle, bool capture_protected_result, bool is_current_vertex_bounded);

   HLSRelationships ComputeHLSRelationships(const DesignFlowStep::RelationshipType relationship_type) const override;

   /**
    * Invalidate the HLS of the functions in stall_requests, so that they are synthesized again with a stall input
    */
   void ComputeRelationships(DesignFlowStepSet& relationship,
                             const DesignFlowStep::RelationshipType relationship_type) override;

   /**
    * @brief compute_function_topological_order compute reachable function topological order
    */
   void compute_function_topological_order();

   bool compute_minmaxII(std::list<OpGraph::vertex_descriptor>& bb_operations, const OpVertexSet& Operations,
                         const unsigned int& ctrl_steps, unsigned int bb_index, unsigned& minII, unsigned& maxII,
                         std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>>& toBeScheduled);

 public:
   parametric_list_based(const ParameterConstRef parameters, const HLS_managerRef HLSMgr, unsigned int _funId,
                         const DesignFlowManager& design_flow_manager,
                         const HLSFlowStepSpecializationConstRef hls_flow_step_specialization);

   DesignFlowStep_Status InternalExec() override;

   /**
    * Function that computes the List-Based scheduling of the graph.
    * @return true in case a solution exists.
    */
   template <bool LPBB_predicate>
   bool exec(const OpVertexSet& operations, unsigned int current_cycle, unsigned II,
             const std::vector<std::pair<OpGraph::vertex_descriptor, OpGraph::vertex_descriptor>>& toBeScheduled,
             unsigned max_iteration_latency, CustomUnorderedMap<OpGraph::vertex_descriptor, unsigned>& tabu_table);

   void Initialize() override;
};
#endif
