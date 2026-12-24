/* The calls of a function pipelined with II=3 (fp_chain) must start a multiple of 3 cycles apart, also with a clock
 * period for which the start of a cycle divided by the period falls below the cycle (12 * 5.6 / 5.6 < 12), and when the
 * function is shared by several callers and is called through a proxy (--enable-function-proxy).
 * The variant is selected with -D:
 * - FP_PHASE_STRAIGHT: two calls whose arguments are ready at different times, after FP_PHASE_DEPTH multiplications;
 * - FP_PHASE_WINDOW: two calls whose arguments are ready together: the second one waits for 3 cycles. The entry checks
 *   the number of cycles too: a start after 2 cycles would be one cycle faster;
 * - FP_PHASE_LOOP: a loop pipelined with II=FP_PHASE_LOOP calls the function. An II that is not a multiple of 3 is an
 *   error;
 * - FP_PHASE_CALLER_II: caller is pipelined too, with this II;
 * - FP_PHASE_SHARED: a second caller, so that with the proxies fp_chain is not a unit of its callers;
 * - FP_PHASE_OVERLAP: the top function calls caller, other and fp_chain. The proxies give them the same unit, and the
 *   starts of fp_chain in caller and other are not known to the top function, so these calls must not overlap;
 * - FP_PHASE_SAME_CALLER: the same with two calls of caller, which can be two units: their starts must not overlap;
 * - FP_PHASE_OVERLAP_LOOP: the same calls in a pipelined loop, whose iterations overlap: an error.
 * - FP_PHASE_DIRECT: the top function calls fp_chain, and then caller while fp_chain is still running;
 * - FP_PHASE_VARIABLE: the number of cycles of fp_chain depends on its arguments.
 * FP_PHASE_II is the II of fp_chain, 3 by default; with 0 it is not pipelined.
 * Testbench: tb_function_pipeline_phase.cpp, the result is checked against the C execution by the co-simulation. */

#ifndef FP_PHASE_II
#define FP_PHASE_II 3
#endif

/* Not inlined, so that it stays a pipelined function */
extern "C" __attribute__((noinline)) unsigned fp_chain(unsigned a, unsigned b)
{
#if FP_PHASE_II > 0
#pragma HLS pipeline II=FP_PHASE_II
#endif
#if defined(FP_PHASE_VARIABLE)
   unsigned acc = 0;
   for(unsigned i = 0; i <= (a & 3); ++i)
   {
      acc += (i + b) * a;
   }
   return acc;
#elif defined(FP_PHASE_DIRECT)
   /* short enough to have a bounded latency also when it is not pipelined */
   return (a * b + 1) * (b + 2);
#else
   return (((a * b + 1) * (b + 2) + 2) * (b + 3) + 3) * (b + 4);
#endif
}

extern "C" __attribute__((noinline)) unsigned caller(unsigned a, unsigned b)
{
#if defined(FP_PHASE_CALLER_II)
#pragma HLS pipeline II=FP_PHASE_CALLER_II
#endif
#if defined(FP_PHASE_LOOP)
   unsigned acc = 0;
   for(unsigned j = 0; j < 8; ++j)
   {
#pragma HLS pipeline II=FP_PHASE_LOOP
      acc += fp_chain(a + j, b ^ j);
   }
   return acc;
#else
   unsigned x = a, y = b;
#pragma HLS unroll
   for(unsigned i = 0; i < FP_PHASE_DEPTH; ++i)
   {
      x = x * (b + i) + i;
      y = y * (a + i) + i;
   }
#if defined(FP_PHASE_OVERLAP) || defined(FP_PHASE_OVERLAP_LOOP)
   return fp_chain(x, b);
#elif defined(FP_PHASE_DIRECT)
   return fp_chain(x, b) + 1;
#elif defined(FP_PHASE_WINDOW)
   return fp_chain(x, b) + fp_chain(y, a);
#else
   return fp_chain(x, b) + fp_chain(y * (a + FP_PHASE_DEPTH) + FP_PHASE_DEPTH, a);
#endif
#endif
}

#if defined(FP_PHASE_SHARED)
extern "C" __attribute__((noinline)) unsigned other(unsigned a, unsigned b)
{
#if defined(FP_PHASE_CALLER_II)
#pragma HLS pipeline II=FP_PHASE_CALLER_II
#endif
   return fp_chain(a, b) + 1;
}
#endif

extern "C" unsigned fp_top(unsigned a, unsigned b)
{
#if defined(FP_PHASE_SHARED) && !defined(FP_PHASE_OVERLAP)
   if(a == 0)
   {
      return other(a, b);
   }
#endif
#if defined(FP_PHASE_OVERLAP)
   /* the argument of other is ready FP_PHASE_DEPTH multiplications after the start of caller, when caller starts
    * fp_chain */
   unsigned x = a;
#pragma HLS unroll
   for(unsigned i = 0; i < FP_PHASE_DEPTH; ++i)
   {
      x = x * (b + i) + i;
   }
#if defined(FP_PHASE_SAME_CALLER)
   return other(caller(a, b) ^ caller(x, a) ^ caller(b, x + 1), a);
#else
   return caller(a, b) ^ other(x, a) ^ fp_chain(b, a + 1);
#endif
#elif defined(FP_PHASE_OVERLAP_LOOP)
   unsigned acc = 0;
   for(unsigned j = 0; j < 8; ++j)
   {
#pragma HLS pipeline
      acc += caller(a + j, b) ^ other(b, j);
   }
   return acc;
#elif defined(FP_PHASE_DIRECT)
   const unsigned x = fp_chain(a, b);
   return x * a * b * a + caller(a * b, b);
#else
   return caller(a, b);
#endif
}
