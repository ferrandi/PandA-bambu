/* Calls of a function pipelined with II=3 (fp_kernel). Its controller runs its stages in a cycle of 3 states and takes a
 * new start only in the first one, so two calls in flight must start a multiple of 3 cycles apart. Straight-line calls
 * are delayed to keep the phase. A loop calling it is pipelined with an II that is a multiple of 3, or else the loop
 * stalls fp_kernel in the cycles in excess: fp_kernel is then synthesized again with a stall input.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_callee.cpp, the result is
 * checked against the C execution by the co-simulation. */
#define N 32
#define CHUNK 4

/* Not inlined, so that it stays a pipelined function */
extern "C" __attribute__((noinline)) int fp_kernel(const int in[CHUNK], int a, int n)
{
#pragma HLS pipeline II=3
   int acc = 0;
   for(int i = 0; i < CHUNK; ++i)
   {
      acc += i < n ? in[i] * a + 3 : 0;
   }
   return acc;
}

extern "C" int lp_sum(const int in[N], int a, int n)
{
#if defined(LP_CALLEE_STRAIGHT)
   /* Straight-line calls whose arguments are ready at different times: without the phase constraint the second and the
    * third call would start 4 and 7 cycles after the first one, which is still running */
   return fp_kernel(in, a, n) + fp_kernel(in + CHUNK, a * a + 1, n - CHUNK) +
          fp_kernel(in + 2 * CHUNK, a / 3 + 1, n - 2 * CHUNK);
#elif defined(LP_CALLEE_MIXED)
   /* the same unit runs the calls of a loop that stalls fp_kernel, of a loop that does not and of a straight-line call:
    * the stall pattern applies only to the states of the first loop */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=4
      acc += fp_kernel(in + j, a, n - j);
   }
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=6
      acc ^= fp_kernel(in + j, a + 1, n - j);
   }
   return acc + fp_kernel(in, a * 3, n);
#elif defined(LP_CALLEE_AUTO_STALL)
   /* the recurrence on s gives minII=6, which cannot be scheduled: bambu stalls fp_kernel at II=7 instead of using 9 */
   int acc = 0;
   int s = a;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline
      s = s * a * a + j;
      acc += fp_kernel(in + j, a, n - j) + s;
   }
   return acc;
#elif defined(LP_CALLEE_TWO) || defined(LP_CALLEE_TWO_II7)
   /* Two calls per iteration: the loop needs two starts of fp_kernel per iteration, both in phase */
   int acc = 0;
   for(int j = 0; j < N; j += 2 * CHUNK)
   {
#if defined(LP_CALLEE_TWO_II7)
      /* not a multiple of 3, and the loop cannot stall a function that it calls twice: an error */
#pragma HLS pipeline II=7
#endif
      acc += fp_kernel(in + j, a, n - j) + fp_kernel(in + j + CHUNK, a, n - j - CHUNK);
   }
   return acc;
#else
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_CALLEE_II6)
#pragma HLS pipeline II=6
#elif defined(LP_CALLEE_II4)
      /* not a multiple of 3: fp_kernel runs 3 cycles out of every 4 and is frozen in the fourth one */
#pragma HLS pipeline II=4
#elif defined(LP_CALLEE_II5)
      /* fp_kernel runs 3 cycles out of every 5 */
#pragma HLS pipeline II=5
#elif defined(LP_CALLEE_II7)
      /* fp_kernel runs 6 cycles out of every 7 */
#pragma HLS pipeline II=7
#endif
      acc += fp_kernel(in + j, a, n - j);
   }
   return acc;
#endif
}
