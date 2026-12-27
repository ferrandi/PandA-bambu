/* Calls of a function pipelined with II=3 (fp_kernel). Its controller runs its stages in a cycle of 3 states and takes
 * a new start only in the first one, so two calls in flight must start a multiple of 3 cycles apart: a loop calling it
 * is pipelined with an II that is a multiple of 3, and straight-line calls are delayed to keep the phase.
 * The variant is selected with --extra-cc-options=-DLP_<variant>, and LP_CALLEE_STP also gives fp_kernel style=stp.
 * Testbench: tb_loop_pipeline_callee.cpp, the result is checked against the C execution by the co-simulation. */
#define N 32
#define CHUNK 4

/* Not inlined, so that it stays a pipelined function */
extern "C" __attribute__((noinline)) int fp_kernel(const int in[CHUNK], int a, int n)
{
#if defined(LP_CALLEE_STP)
#pragma HLS pipeline II=3 style=stp
#else
#pragma HLS pipeline II=3
#endif
   int acc = 0;
   for(int i = 0; i < CHUNK; ++i)
   {
      acc += i < n ? in[i] * a + 3 : 0;
   }
   return acc;
}

/* Not inlined, with a latency that depends on x: a loop that calls it waits for it. Its argument does not come from
 * memory, so that the loop does not access the memory that fp_kernel reads */
extern "C" __attribute__((noinline)) int slow(int x)
{
   int r = 0;
   for(int i = 0; i < (x & 3); ++i)
   {
      r += i ^ x;
   }
   return r;
}

#if defined(LP_CALLEE_WAIT_FUNCTION) || defined(LP_CALLEE_WAIT_FUNCTION_TWO)
/* A pipelined function that waits for slow is started again only when it is done, so one call of fp_kernel never
 * overlaps the next one, for any II. With two calls, the wait can put the second one out of phase: an error */
extern "C" __attribute__((noinline)) int wait_kernel(const int in[CHUNK], int a, int n)
{
#if defined(LP_CALLEE_WAIT_FUNCTION)
#pragma HLS pipeline II=4
   return fp_kernel(in, a, n) + slow(a);
#else
#pragma HLS pipeline II=6
   return fp_kernel(in, a, n) + fp_kernel(in, a * a + 1, n) + slow(a);
#endif
}
#endif

#if defined(LP_CALLEE_TWO_FUNCTION_II3) || defined(LP_CALLEE_TWO_FUNCTION_II6)
/* A pipelined function that calls fp_kernel twice needs II=6. With II=3 it is an error: its callers would start it
 * every 3 cycles, whatever II is scheduled */
extern "C" __attribute__((noinline)) int two_kernel(const int in[CHUNK], int a, int n)
{
#if defined(LP_CALLEE_TWO_FUNCTION_II3)
#pragma HLS pipeline II=3
#else
#pragma HLS pipeline II=6
#endif
   return fp_kernel(in, a, n) + fp_kernel(in, a * a + 1, n);
}
#endif

extern "C" int lp_sum(const int in[N], int a, int n)
{
#if defined(LP_CALLEE_STRAIGHT)
   /* Straight-line calls whose arguments are ready at different times: without the phase constraint the second and the
    * third call would start 4 and 7 cycles after the first one, which is still running */
   return fp_kernel(in, a, n) + fp_kernel(in + CHUNK, a * a + 1, n - CHUNK) +
          fp_kernel(in + 2 * CHUNK, a / 3 + 1, n - 2 * CHUNK);
#elif defined(LP_CALLEE_AFTER)
   /* The second call starts as soon as the first one ends: also with --registered-inputs=yes, which adds one step to
    * the schedule of fp_kernel, it must find the function in its first state */
   int acc = fp_kernel(in, a, n);
   return acc + fp_kernel(in + CHUNK, acc, n - CHUNK);
#elif defined(LP_CALLEE_TWO)
   /* Two calls per iteration: the loop needs two starts of fp_kernel per iteration, both in phase */
   int acc = 0;
   for(int j = 0; j < N; j += 2 * CHUNK)
   {
      acc += fp_kernel(in + j, a, n - j) + fp_kernel(in + j + CHUNK, a, n - j - CHUNK);
   }
   return acc;
#elif defined(LP_CALLEE_FEEDBACK)
   /* prev is ready too late for the next iteration, so the scheduler moves its PHI to a later stage, and the
    * division with it. The second call waits for the division and then for the next cycle in phase with the first
    * call */
   int acc = 0, prev = 1;
   for(int j = 0; j < N; j += CHUNK)
   {
      acc += fp_kernel(in + j, a, n - j) ^ fp_kernel(in + j, prev / 3 + 1, n - j);
      int t = j * 13 + a;
      t = t * t + j;
      t = t * (t + 3) + 1;
      prev = t * (t ^ 5) + j;
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_FUNCTION) || defined(LP_CALLEE_WAIT_FUNCTION_TWO)
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
      acc += wait_kernel(in + j, a + (j >> 2), n - j);
   }
   return acc;
#elif defined(LP_CALLEE_TWO_FUNCTION_II3) || defined(LP_CALLEE_TWO_FUNCTION_II6)
   int acc = two_kernel(in, a * a + 1, n) + two_kernel(in + CHUNK, a, n - CHUNK);
   for(int j = 0; j < N; j += CHUNK)
   {
      acc += two_kernel(in + j, a + (j >> 2), n - j);
   }
   return acc;
#elif defined(LP_CALLEE_WAIT) || defined(LP_CALLEE_WAIT_AUTO)
   /* The loop waits for slow while the calls of fp_kernel of the previous iterations go on: the next call would start
    * out of phase. With the pragma it is an error, without the loop is not pipelined. */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_CALLEE_WAIT)
#pragma HLS pipeline II=6
#endif
      acc += fp_kernel(in + j, a, n - j) + slow(a + (j >> 2));
   }
   return acc;
#else
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_CALLEE_II6)
#pragma HLS pipeline II=6
#elif defined(LP_CALLEE_II4)
      /* not a multiple of 3: an error */
#pragma HLS pipeline II=4
#endif
      acc += fp_kernel(in + j, a, n - j);
   }
   return acc;
#endif
}
