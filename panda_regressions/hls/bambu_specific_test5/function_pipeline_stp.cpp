/* Functions pipelined with style=stp. The pipeline must do nothing in the stages that hold no call: before the first
 * call, in the gaps between two calls and after the last one. If it runs there, it repeats writes with old operands,
 * updates its static variables and reads channels, and the simulation may never end.
 * The variant is selected with --extra-cc-options=-DFP_STP_<variant>. Testbench: tb_function_pipeline_stp.cpp, compiled
 * with the same define. The calls of an stp function from a pipelined loop are in loop_pipeline_pipelined_callee.cpp.
 */
#define LEN 16

#if defined(FP_STP_CHANNEL)
#include "ac_channel.h"

/* The pipelined function is the top function, and both its operand and its result go through a channel */
void fp_top(ac_channel<int>& in, ac_channel<int>& out, int k)
{
#pragma HLS pipeline II = 1 style = stp
   int v = in.read();
   out.write(v * k * v);
}
#elif defined(FP_STP_LOAD)
/* The loop is not pipelined: it waits for each call, and the pipeline is empty between two of them */
extern "C" __attribute__((noinline)) int fp_load(const int in[4], int a, int n)
{
#pragma HLS pipeline II = 2 style = stp
   int acc = 0;
   for(int i = 0; i < 4; ++i)
   {
      acc += i < n ? in[i] * a + 3 : 0;
   }
   return acc;
}

extern "C" int fp_top(const int in[LEN], int a)
{
   int acc = 0;
   for(int j = 0; j < LEN; j += 4)
   {
      acc += fp_load(in + j, a, LEN - 2 - j);
   }
   return acc;
}
#elif defined(FP_STP_STORE)
extern "C" __attribute__((noinline)) void fp_store(int* out, int i, int v)
{
#pragma HLS pipeline II = 1 style = stp
   out[i] = v * 3 + 1;
}

extern "C" int fp_top(int out[LEN], int a)
{
   for(int i = 0; i < LEN; ++i)
   {
      fp_store(out, i, a + i);
   }
   /* the last call has ended: if it writes again, this value is lost */
   out[LEN - 1] = 77;
   int acc = 0;
   for(int i = 0; i < LEN; ++i)
   {
      acc += out[i];
   }
   return acc;
}
#elif defined(FP_STP_STATIC)
extern "C" __attribute__((noinline)) int fp_count(int v)
{
#pragma HLS pipeline II = 1 style = stp
   static int count = 0;
   count += v;
   return count;
}

extern "C" int fp_top(const int in[LEN], int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
      acc += fp_count(in[i]);
   }
   return acc;
}
#elif defined(FP_STP_WAIT)
/* Not inlined, with a latency that depends on v: the pipeline waits for it in the middle of a call */
extern "C" __attribute__((noinline)) int fp_slow(int v)
{
   int ones = 0;
   while(v)
   {
      ones += v & 1;
      v = static_cast<int>(static_cast<unsigned>(v) >> 1);
   }
   return ones;
}

extern "C" __attribute__((noinline)) int fp_wait(int v, int k)
{
#pragma HLS pipeline II = 1 style = stp
   return v * k * v + fp_slow(v) * k;
}

extern "C" int fp_top(const int in[LEN], int k)
{
   int acc = 0;
   for(int i = 0; i < LEN; ++i)
   {
      acc = acc * 3 + fp_wait(in[i], k);
   }
   return acc;
}
#else
#error "select a variant"
#endif
