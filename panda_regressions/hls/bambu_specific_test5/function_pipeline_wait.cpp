/* Pipelined functions that wait for an operation of unbounded latency. Other units run beside the wait and end before
 * it: their results are kept in a queue until the pipeline moves. The stages that hold no call must not add a value to
 * that queue nor take one from it, otherwise a call gets the result of another one.
 * The variant is selected with --extra-cc-options=-DFP_WAIT_<variant>, the pragma with -DFP_WAIT_II=<n> and
 * -DFP_WAIT_STP for style=stp instead of the default style=frp. -DFP_WAIT_CALLEE_II=<n> sets the II of the pipelined
 * function that FP_WAIT_CALL and FP_WAIT_CALL_TWO call. Testbench: tb_function_pipeline_wait.cpp.
 */
#define LEN 16

#ifndef FP_WAIT_II
#define FP_WAIT_II 1
#endif

#ifndef FP_WAIT_CALLEE_II
#define FP_WAIT_CALLEE_II 1
#endif

#define FP_PRAGMA_TEXT(text) _Pragma(#text)
#define FP_PRAGMA(text) FP_PRAGMA_TEXT(text)
#if defined(FP_WAIT_STP)
#define FP_PIPELINE FP_PRAGMA(HLS pipeline II = FP_WAIT_II style = stp)
#else
#define FP_PIPELINE FP_PRAGMA(HLS pipeline II = FP_WAIT_II style = frp)
#endif

/* Not inlined, with a latency that depends on v */
extern "C" __attribute__((noinline)) int fp_ones(int v)
{
   int ones = 0;
   while(v)
   {
      ones += v & 1;
      v = static_cast<int>(static_cast<unsigned>(v) >> 1);
   }
   return ones;
}

#if defined(FP_WAIT_ONE)
/* The multipliers run beside the wait */
extern "C" __attribute__((noinline)) int fp_wait(int v, int k)
{
   FP_PIPELINE
   return v * k * v + fp_ones(v) * k;
}
#elif defined(FP_WAIT_TWO) || defined(FP_WAIT_LAST)
extern "C" __attribute__((noinline)) int fp_thirds(int v)
{
   int sum = 0;
   while(v > 3 || v < -3)
   {
      sum += v;
      v /= 3;
   }
   return sum;
}

/* Two waits side by side: the pipeline moves when both have ended */
extern "C" __attribute__((noinline)) int fp_wait(int v, int k)
{
   FP_PIPELINE
#if defined(FP_WAIT_TWO)
   return fp_ones(v) * k + fp_thirds(k * v) * v;
#else
   /* with II=2 the product takes the first cycle of the interval, and both waits start in the last one */
   const int t = v * k;
   return fp_ones(t) * k + fp_thirds(t) * v;
#endif
}
#elif defined(FP_WAIT_CALL) || defined(FP_WAIT_CALL_TWO)
extern "C" __attribute__((noinline)) int fp_poly(int v, int k)
{
#pragma HLS pipeline II = FP_WAIT_CALLEE_II
   return (v * k + 3) * (v - k) * v;
}

/* A call to a pipelined function beside the wait: it goes on while the caller waits, also with style=stp */
extern "C" __attribute__((noinline)) int fp_wait(int v, int k)
{
   FP_PIPELINE
   const int p = fp_poly(v, k);
#if defined(FP_WAIT_CALL)
   return p + fp_ones(v) * k;
#else
   /* two waits side by side */
   return p + fp_ones(v) * k + fp_ones(v ^ k);
#endif
}
#else
#error "select a variant"
#endif

/* Each iteration makes two calls, then leaves the pipeline empty */
extern "C" int fp_top(const int in[LEN], int k)
{
   int acc = 0;
   for(int i = 0; i < LEN; i += 2)
   {
      const int a = fp_wait(in[i], k);
      const int b = fp_wait(in[i + 1], k + 1);
      acc = acc * 3 + a * 2 + b;
   }
   return acc;
}
