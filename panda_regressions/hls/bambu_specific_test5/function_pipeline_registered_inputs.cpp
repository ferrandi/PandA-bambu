/* A chain of dependent multiplications, pipelined with II=3, whose inputs are registered. The step that registers them
 * is counted in the latency, which must be a multiple of 3. LP_MULTIPLICATIONS sets the latency without that step: when
 * the last group of 3 steps has a free one the registered inputs cost nothing, otherwise they cost 3 cycles.
 * - default: the chain is the top function, with --registered-inputs=yes;
 * - LP_SHARED: the only unit of the chain is shared by many calls, so its inputs are registered because the
 *   multiplexers do not fit in the slack of its schedule. The slack is known only after the scheduling, which is then
 *   repeated.
 * - LP_LOOP: a loop pipelined with II=3 calls the chain.
 * LP_STYLE is the style of the pipeline, frp by default. With LP_STYLE=stp the results are checked also without
 * registered inputs.
 * The entries of the list check the number of cycles, the co-simulation checks the results.
 * Testbench: tb_function_pipeline_registered_inputs.cpp. */
#ifndef LP_STYLE
#define LP_STYLE frp
#endif

#if defined(LP_SHARED) || defined(LP_LOOP)
extern "C" __attribute__((noinline)) int fp_chain(int a, int b)
#else
extern "C" int fp_top(int a, int b)
#endif
{
#pragma HLS pipeline II=3 style=LP_STYLE
   int r = a;
#pragma HLS unroll
   for(int i = 0; i < LP_MULTIPLICATIONS; ++i)
   {
      r = r * (b + i) + i;
   }
   return r;
}

#if defined(LP_SHARED)
extern "C" int fp_top(int a, int b)
{
   int s = fp_chain(a, b);
   s += fp_chain(s, a);
   s ^= fp_chain(b, s);
   s += fp_chain(a + b, b) - fp_chain(b, a * a);
   return s - fp_chain(s, s >> 3);
}
#elif defined(LP_LOOP)
extern "C" int fp_top(int a, int b)
{
   int acc = 0;
   for(int j = 0; j < 6; ++j)
   {
#pragma HLS pipeline II=3
      acc += fp_chain(a + j, b ^ j);
   }
   return acc;
}
#endif
