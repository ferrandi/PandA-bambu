// Copyright (C) 2023-2026 Politecnico di Milano
//
// Part of the PandA/Bambu MDPI Library, under the Apache License v2.0 with LLVM Exceptions.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//    author Michele Fiorito <michele.fiorito@polimi.it>
//    author Jesun Firoz <jesun.firoz@pnnl.gov>
//


#include <mdpi/mdpi.h>

#define __BAMBU_IPC_ENTITY MDPI_ENTITY_SIM

#include <mdpi/mdpi_debug.h>

#if __M_OUT_LVL <= 4
#define NDEBUG
#endif

#include <mdpi/mdpi_ipc.h>

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define byte_offset(i) ((i & 3) << 3)

#define terminate_if_not(op_type)                                                                         \
   if(__m_ipc_operation.type != (op_type))                                                                \
   {                                                                                                      \
      error("Exeception occurred on the host: %s\n", mdpi_state_str(__m_ipc_operation.payload.sc.state)); \
      __fini_trigger = 0;                                                                                 \
      __ipc_fini(__BAMBU_IPC_ENTITY);                                                                     \
      exit(EXIT_FAILURE);                                                                                 \
   }

static int __fini_trigger = 1;
// Clocked RTL can run before the control TB publishes READY, and on the edge
// that receives END. Timing RPCs are valid only inside a live simulation.
static int __m_memory_ready = 0;
static int __m_memory_cycle_valid = 0;
static int __m_memory_reset_sent = 0;
static unsigned long long __m_memory_cycle = 0;
static clock_t __m_runtime;

static void __attribute__((constructor)) __m_init()
{
   debug("Initializing...\n");

   __m_runtime = clock();

   __ipc_init(__BAMBU_IPC_ENTITY);

   debug("Initialization successful\n");
}

static void __attribute__((destructor)) __m_fini()
{
   if(__fini_trigger)
   {
      __ipc_exit(MDPI_IPC_STATE_REQUEST, MDPI_STATE_END, EXIT_SUCCESS);
      __ipc_fini(__BAMBU_IPC_ENTITY);
      debug("Finalization successful\n");
      info("Runtime: %.3f\n", (double)(clock() - __m_runtime) / CLOCKS_PER_SEC);
   }
}

int m_fini()
{
   __m_memory_ready = 0;
   int retval;

   // NOTE: here it is "safe" to read from __m_ipc_operation without lock since this should be the last communication
   assert(__m_ipc_operation.type == MDPI_OP_TYPE_STATE_CHANGE && "Unexpected cosim end state.");
   retval = ((uint16_t)(__m_ipc_operation.payload.sc.retval) << 8) | (__m_ipc_operation.payload.sc.state & 0xFF);

   __fini_trigger = 0;
   __ipc_fini(__BAMBU_IPC_ENTITY);

   debug("Finalization successful\n");
   info("Runtime: %.3f\n", (double)(clock() - __m_runtime) / CLOCKS_PER_SEC);
   return retval;
}

unsigned int m_next(unsigned int state)
{
   mdpi_state_t state_next = MDPI_STATE_UNDEFINED;
   uint16_t retval = 0;

   debug("Current state: %s\n", mdpi_state_str((mdpi_state_t)(state)));
   switch(state)
   {
      case MDPI_STATE_READY:
         do
         {
            __ipc_reserve();
            __m_ipc_operation.type = MDPI_OP_TYPE_STATE_CHANGE;
            __m_ipc_operation.payload.sc.state = (mdpi_state_t)(state);
            __ipc_request();
            debug("Next state required\n");
            __ipc_wait(MDPI_IPC_STATE_RESPONSE);
            state_next = __m_ipc_operation.payload.sc.state;
            retval = __m_ipc_operation.payload.sc.retval;
            // The peer may exit immediately after publishing a terminal response.
            if(state_next != MDPI_STATE_END && state_next != MDPI_STATE_ERROR && state_next != MDPI_STATE_ABORT)
            {
               __ipc_release();
            }
         } while(state_next == state);
         break;
      default:
         error("Unexpected state received from simulator: %s (%u)\n", mdpi_state_str((mdpi_state_t)(state)), state);
         abort();
         break;
   }
   debug("Next state: %s\n", mdpi_state_str((mdpi_state_t)(state_next)));
   if(state_next == MDPI_STATE_ERROR)
   {
      state_next = MDPI_STATE_END;
   }

   assert((state_next == MDPI_STATE_SETUP || state_next == MDPI_STATE_END || state_next == MDPI_STATE_ABORT) &&
          "Unexpected state required.");

   __m_memory_ready = state_next == MDPI_STATE_SETUP;
   __m_memory_cycle_valid = 0;
   __m_memory_reset_sent = 0;
   return (retval << 8) | (state_next & 0xFF);
}

int m_read(mdpi_idx_t id, svLogicVecVal* data, uint16_t bitsize, ptr_t addr, int8_t cmd)
{
   int retval;
   const mdpi_op_type_t op_type = MDPI_OP_TYPE_IF_READ;
   __ipc_reserve();
   __m_ipc_operation.type = op_type;
   __m_ipc_operation.payload.interface.id = id;
   __m_ipc_operation.payload.interface.info = cmd;
   __m_ipc_operation.payload.interface.addr = addr;
   __m_ipc_operation.payload.interface.bitsize = bitsize;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);

   terminate_if_not(op_type);

   retval = __m_ipc_operation.payload.interface.info;
   debug("Interface %u read state -> %d.\n", id, retval);

   if(__m_ipc_operation.payload.interface.id == id)
   {
      uint16_t i, size = bitsize / 8 + ((bitsize % 8) != 0);
#pragma unroll(4)
      for(i = 0; i < size; ++i)
      {
         byte_t mem = __m_ipc_operation.payload.interface.buffer[i];
         if(i % 4)
         {
            data[i / 4].aval |= (unsigned int)(mem) << byte_offset(i);
         }
         else
         {
            data[i / 4].aval = mem;
            data[i / 4].bval = 0;
         }
      }
   }
   else if(__m_ipc_operation.payload.interface.id == MDPI_IF_IDX_EMPTY)
   {
      debug("Fake pipelined read operation on interface %u.\n", id);
   }
   else
   {
      error("Read operation on uninitialized interface %u.\n", id);
      abort();
   }
   __ipc_release();
   return retval;
}

int m_write(mdpi_idx_t id, const svLogicVecVal* data, uint16_t bitsize, ptr_t addr, int8_t cmd)
{
   int retval;
   uint16_t i;
   const uint16_t bsize = (bitsize / 8) + ((bitsize % 8) != 0);
   const mdpi_op_type_t op_type = MDPI_OP_TYPE_IF_WRITE;
   __ipc_reserve();
   __m_ipc_operation.type = op_type;
   __m_ipc_operation.payload.interface.id = id;
   __m_ipc_operation.payload.interface.info = cmd;
   __m_ipc_operation.payload.interface.addr = addr;
   __m_ipc_operation.payload.interface.bitsize = bitsize;
#pragma unroll(4)
   for(i = 0; i < bsize; ++i)
   {
#ifndef NDEBUG
      byte_t bdata_byte = data[i / 4].bval >> byte_offset(i);
      if(bitsize >= (i * 8))
      {
         assert((bdata_byte == 0) && "Memory write data must not contain undefined states X or Z from "
                                     "the simulation");
      }
      else
      {
         byte_t mask = (byte_t)((1 << (bitsize & 7)) - 1);
         assert(((bdata_byte & mask) == 0) && "Memory write data must not contain undefined states X or Z from "
                                              "the simulation");
      }
#endif
      __m_ipc_operation.payload.interface.buffer[i] = data[i / 4].aval >> byte_offset(i);
   }
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);

   terminate_if_not(op_type);

   retval = __m_ipc_operation.payload.interface.info;
   debug("Interface %u write state -> %d.\n", id, retval);

   if(__m_ipc_operation.payload.interface.id == MDPI_IF_IDX_EMPTY)
   {
      debug("Fake pipelined write operation on interface %u.\n", id);
   }
   else if(__m_ipc_operation.payload.interface.id != id)
   {
      error("Write operation on uninitialized interface %u.\n", id);
      abort();
   }
   __ipc_release();
   return retval;
}

int m_state(mdpi_idx_t id, int data)
{
   int retval;
   __ipc_reserve();
   __m_ipc_operation.type = MDPI_OP_TYPE_IF_INFO;
   __m_ipc_operation.payload.interface.id = id;
   __m_ipc_operation.payload.interface.info = data;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);

   terminate_if_not(MDPI_OP_TYPE_IF_INFO);

   retval = __m_ipc_operation.payload.interface.info;

   if(__m_ipc_operation.payload.interface.id == MDPI_IF_IDX_EMPTY)
   {
      debug("Fake state operation on interface %u.\n", id);
   }
   else if(__m_ipc_operation.payload.interface.id != id)
   {
      error("State operation on uninitialized interface %u.\n", id);
      abort();
   }
   __ipc_release();

   debug("Interface %u state(%d) -> %d.\n", id, data, retval);

   return retval;
}

void m_builtin_exit(int status)
{
   debug("Emulated exit(%d)\n", status);
   __ipc_reserve();
   __m_ipc_operation.type = MDPI_OP_TYPE_IF_EXIT;
   __m_ipc_operation.payload.interface.id = MDPI_IF_IDX_EMPTY;
   __m_ipc_operation.payload.interface.info = status;
   __m_ipc_operation.payload.interface.bitsize = 32;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);
   __ipc_release();

   m_fini();
}

// Non-blocking memory operations for Ramulator2 integration

int m_read_request(mdpi_idx_t id, uint16_t bitsize, ptr_t addr, int8_t cmd)
{
   int retval;
   const mdpi_op_type_t op_type = MDPI_OP_TYPE_IF_READ_REQUEST;
   if(!bitsize || bitsize > sizeof(__m_ipc_operation.payload.interface.buffer) * 8)
   {
      error("Invalid asynchronous read size: %u bits.\n", bitsize);
      return -1;
   }
   __ipc_reserve();
   __m_ipc_operation.type = op_type;
   __m_ipc_operation.payload.interface.id = id;
   __m_ipc_operation.payload.interface.info = cmd;
   __m_ipc_operation.payload.interface.addr = addr;
   __m_ipc_operation.payload.interface.bitsize = bitsize;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);

   terminate_if_not(op_type);

   retval = __m_ipc_operation.payload.interface.info;
   debug("Interface %u read_request state -> %d.\n", id, retval);
   __ipc_release();
   return retval;
}

int m_read_complete(mdpi_idx_t id, svLogicVecVal* data)
{
   return m_read_complete_ch(id, 0, data);
}

int m_read_complete_ch(mdpi_idx_t id, uint8_t channel, svLogicVecVal* data)
{
   int retval;
   const mdpi_op_type_t op_type = MDPI_OP_TYPE_IF_READ_COMPLETE;
   if(!data)
   {
      error("Null data buffer for Ramulator completion polling on interface %u.\n", id);
      abort();
   }
   memset(data, 0, sizeof(__m_ipc_operation.payload.interface.buffer) / sizeof(data[0].aval) * sizeof(*data));
   __ipc_reserve();
   __m_ipc_operation.type = op_type;
   __m_ipc_operation.payload.interface.id = id;
   __m_ipc_operation.payload.interface.info = channel;
   __m_ipc_operation.payload.interface.bitsize = 0;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);

   terminate_if_not(op_type);

   retval = __m_ipc_operation.payload.interface.info;
   debug("Interface %u read_complete_ch (channel %u) state -> %d.\n", id, channel, retval);

   if(retval > 0 && __m_ipc_operation.payload.interface.id == id)
   {
      uint16_t i, size = __m_ipc_operation.payload.interface.bitsize / 8 +
                         ((__m_ipc_operation.payload.interface.bitsize % 8) != 0);
#pragma unroll(4)
      for(i = 0; i < size; ++i)
      {
         byte_t mem = __m_ipc_operation.payload.interface.buffer[i];
         if(i % 4)
         {
            data[i / 4].aval |= (unsigned int)(mem) << byte_offset(i);
         }
         else
         {
            data[i / 4].aval = mem;
            data[i / 4].bval = 0;
         }
      }
   }
   __ipc_release();
   if(retval < 0)
   {
      error("Ramulator completion polling failed on interface %u, channel %u: %d.\n", id, channel, retval);
      abort();
   }
   return retval;
}

int m_write_request(mdpi_idx_t id, const svLogicVecVal* data, uint16_t bitsize, ptr_t addr, uint8_t shift)
{
   return m_write_request_ch(id, data, bitsize, addr, shift, 0);
}

int m_write_request_ch(mdpi_idx_t id, const svLogicVecVal* data, uint16_t bitsize, ptr_t addr,
                       uint8_t shift, uint8_t channel)
{
   int retval;
   uint16_t i;
   const uint16_t bsize = (bitsize / 8) + ((bitsize % 8) != 0);
   const mdpi_op_type_t op_type = MDPI_OP_TYPE_IF_WRITE_REQUEST;
   if(!data || !bitsize || bsize > sizeof(__m_ipc_operation.payload.interface.buffer) || shift)
   {
      error("Invalid asynchronous write size, data or shift: %u bits, shift %u.\n", bitsize, shift);
      return -1;
   }
   __ipc_reserve();
   __m_ipc_operation.type = op_type;
   __m_ipc_operation.payload.interface.id = id;
   __m_ipc_operation.payload.interface.info = channel;
   __m_ipc_operation.payload.interface.addr = addr;
   __m_ipc_operation.payload.interface.bitsize = bitsize;
#pragma unroll(4)
   for(i = 0; i < bsize; ++i)
   {
      __m_ipc_operation.payload.interface.buffer[i] = data[i / 4].aval >> byte_offset(i);
   }
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);

   terminate_if_not(op_type);

   retval = __m_ipc_operation.payload.interface.info;
   debug("Interface %u write_request state -> %d.\n", id, retval);
   __ipc_release();
   return retval;
}

void m_memory_reset(void)
{
   if(!__m_memory_ready || __m_memory_reset_sent) return;
   __ipc_reserve();
   __m_ipc_operation.type = MDPI_OP_TYPE_MEM_RESET;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);
   terminate_if_not(MDPI_OP_TYPE_MEM_RESET);
   __ipc_release();
   __m_memory_reset_sent = 1;
   __m_memory_cycle_valid = 0;
}

void m_memory_tick(unsigned long long cycle)
{
   if(!__m_memory_ready) return;
   // All posedge owners call this before accessing memory. Coalesce equal
   // targets locally so a 32-bank model does not perform 32 identical IPCs.
   // Different targets still reach the driver, including invalid backwards time.
   if(__m_memory_cycle_valid && cycle == __m_memory_cycle) return;
   __ipc_reserve();
   __m_ipc_operation.type = MDPI_OP_TYPE_MEM_TICK;
   __m_ipc_operation.payload.interface.addr = cycle;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);
   terminate_if_not(MDPI_OP_TYPE_MEM_TICK);
   __ipc_release();
   __m_memory_cycle = cycle;
   __m_memory_cycle_valid = 1;
   __m_memory_reset_sent = 0;
}

unsigned int m_memory_period_ps(void)
{
   unsigned int period;
   if(!__m_memory_ready) return 0;
   __ipc_reserve();
   __m_ipc_operation.type = MDPI_OP_TYPE_MEM_PERIOD_PS;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);
   terminate_if_not(MDPI_OP_TYPE_MEM_PERIOD_PS);
   period = (unsigned int)__m_ipc_operation.payload.memory_time;
   __ipc_release();
   return period;
}

void m_memory_tick_native(unsigned long long tick)
{
   if(!__m_memory_ready || (__m_memory_cycle_valid && tick == __m_memory_cycle)) return;
   __ipc_reserve();
   __m_ipc_operation.type = MDPI_OP_TYPE_MEM_NATIVE_TICK;
   __m_ipc_operation.payload.memory_time = tick;
   __ipc_request();
   __ipc_wait(MDPI_IPC_STATE_RESPONSE);
   terminate_if_not(MDPI_OP_TYPE_MEM_NATIVE_TICK);
   __ipc_release();
   __m_memory_cycle = tick;
   __m_memory_cycle_valid = 1;
   __m_memory_reset_sent = 0;
}
