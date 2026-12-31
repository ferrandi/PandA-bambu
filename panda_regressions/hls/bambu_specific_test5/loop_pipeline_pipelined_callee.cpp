/* Calls of a function pipelined with II=3 (fp_kernel). Its controller runs its stages in a cycle of 3 states and takes
 * a new start only in the first one, so two calls in flight must start a multiple of 3 cycles apart. Straight-line
 * calls are delayed to keep the phase. A loop calling it is pipelined with an II that is a multiple of 3, or else the
 * loop stalls fp_kernel in the cycles in excess: fp_kernel is then synthesized again with a stall input.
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

#if defined(LP_CALLEE_WAIT_FUNCTION_STALL)
/* With style=stp, the wait for slow freezes the running call of fp_kernel when fp_kernel has a stall input. The
 * argument delays the start of slow, so that the wait falls in the middle of a stage of fp_kernel */
extern "C" __attribute__((noinline)) int stp_wait_kernel(const int in[CHUNK], int a, int n)
{
#pragma HLS pipeline II=6 style=stp
   return fp_kernel(in, a, n) * 2 + slow((a + n) ^ (n * 5 + 1));
}
#endif

#if defined(LP_CALLEE_TWO_FUNCTION_II3) || defined(LP_CALLEE_TWO_FUNCTION_II6) || defined(LP_CALLEE_WAIT_UNSTALLABLE)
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

#if defined(LP_CALLEE_STORE)
/* A pipelined function that writes memory */
extern "C" __attribute__((noinline)) void fp_store(int out[CHUNK], int a, int j)
{
#pragma HLS pipeline II=4
   const int x = a * j + 1;
   for(int i = 0; i < CHUNK; ++i)
   {
      out[i] = x + i * 7;
   }
}
#endif

#if defined(LP_CALLEE_SHARED_TWO)
/* Another pipelined function that reads memory */
extern "C" __attribute__((noinline)) int fp_pair(const int in[CHUNK], int a)
{
#pragma HLS pipeline II=3
   return (in[0] ^ a) * in[1];
}
#endif

#if defined(LP_CALLEE_PRIVATE_READ) || defined(LP_CALLEE_PROXY_READ)
/* A pipelined function that uses the memory bus in every cycle */
extern "C" __attribute__((noinline)) int fp_dense(const int in[N], int a)
{
#pragma HLS pipeline II=2
   const int x = in[(a * a) & (N - 1)];
   const int y = in[(x * a + 5) & (N - 1)];
   const int z = in[(a + 9) & (N - 1)] ^ in[(a * 3 + 2) & (N - 1)];
   return x ^ (y * 3) ^ z;
}
#endif

#if defined(LP_CALLEE_PROXY_READ)
/* A memory that two functions access directly: other reads it through a proxy, not through the bus */
static int shared[N];
extern "C" __attribute__((noinline)) int other(int a)
{
   int acc = 0;
   for(int i = 0; i < 7; ++i)
   {
      acc = (acc ^ shared[(a + i) & (N - 1)]) * 3;
   }
   return acc;
}
#endif

#if defined(LP_CALLEE_SHARED_NESTED)
/* A pipelined function that reads memory only through the function it calls */
extern "C" __attribute__((noinline)) int fp_inner(const int in[N], int a)
{
#pragma HLS pipeline II=2
   const int k = (a * 7) * (a + 3) * (a + 11);
   const int v = in[k & (N - 1)];
   return v * a * (v + 1);
}

extern "C" __attribute__((noinline)) int fp_outer(const int in[N], int a)
{
#pragma HLS pipeline II=2
   return fp_inner(in, a) * 5 + a;
}
#endif

#if defined(LP_CALLEE_SHARED_LOCAL)
/* The address of the second load is the value of the first one */
extern "C" __attribute__((noinline)) int fp_chase(const int* p, int a)
{
#pragma HLS pipeline II=4
   const int v = p[a & (N - 1)];
   const int w = p[(v ^ a) & (N - 1)];
   return v * a * (w + 1);
}
#endif

#if defined(LP_CALLEE_WAIT_II1_READ)
/* A function with II=1 that reads memory some cycles after its start */
extern "C" __attribute__((noinline)) int fp_one(const int in[N], int a, int b)
{
#pragma HLS pipeline II=1
   const int k = ((a * b) * (a + 7)) * b;
   return in[k & (N - 1)] * a + b;
}
#endif

#if defined(LP_CALLEE_WAIT_FUNCTION_READ)
/* Its loads leave a free cycle between them */
extern "C" __attribute__((noinline)) int fp_gap(const int in[N], int a)
{
#pragma HLS pipeline II=4
   const int x = in[a & (N - 1)];
   const int z = in[(a + 5) & (N - 1)];
   const int y = in[(x ^ a) & (N - 1)];
   return x ^ (y * 3) ^ z;
}

/* A pipelined function that waits for slow: the call of fp_gap goes on during the wait */
extern "C" __attribute__((noinline)) int wait_reader(const int in[N], int a, int n)
{
#pragma HLS pipeline II=8
   return fp_gap(in, a) + in[(slow(a) + n) & (N - 1)];
}
#endif

#if defined(LP_CALLEE_CALLERS)
/* Three callers of fp_kernel: two loops that stall it in different patterns, and a loop that stalls it when it waits
 * for slow */
extern "C" __attribute__((noinline)) int loop_caller_ii4(const int in[N], int a, int n)
{
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=4
      acc += fp_kernel(in + j, a, n - j);
   }
   return acc;
}

extern "C" __attribute__((noinline)) int loop_caller_ii5(const int in[N], int a, int n)
{
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=5
      acc ^= fp_kernel(in + j, a + 1, n - j);
   }
   return acc;
}

extern "C" __attribute__((noinline)) int wait_caller(const int in[N], int a, int n)
{
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline
      acc += fp_kernel(in + j, a + 2, n - j) + slow(a * (j >> 2) + n);
   }
   return acc;
}
#endif

#if defined(LP_CALLEE_STORE)
extern "C" int lp_sum(const int in[N], int a, int n, int out[N])
#else
extern "C" int lp_sum(const int in[N], int a, int n)
#endif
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
#elif defined(LP_CALLEE_AFTER)
   /* The second call starts as soon as the first one ends: also with --registered-inputs=yes, which adds one step to
    * the schedule of fp_kernel, it must find the function in its first state */
   int acc = fp_kernel(in, a, n);
   return acc + fp_kernel(in + CHUNK, acc, n - CHUNK);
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
#elif defined(LP_CALLEE_WAIT_FUNCTION_STALL)
   /* the first loop gives fp_kernel the stall input, for the steps of its pattern only: stp_wait_kernel must add the
    * step of its wait */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=7
      acc += fp_kernel(in + j, a, n - j);
   }
   for(int j = 0; j < N; j += CHUNK)
   {
      acc ^= stp_wait_kernel(in + j, a + (j >> 2), n - j);
   }
   return acc;
#elif defined(LP_CALLEE_TWO_FUNCTION_II3) || defined(LP_CALLEE_TWO_FUNCTION_II6)
   int acc = two_kernel(in, a * a + 1, n) + two_kernel(in + CHUNK, a, n - CHUNK);
   for(int j = 0; j < N; j += CHUNK)
   {
      acc += two_kernel(in + j, a + (j >> 2), n - j);
   }
   return acc;
#elif defined(LP_CALLEE_WAIT) || defined(LP_CALLEE_WAIT_II4) || defined(LP_CALLEE_WAIT_AUTO)
   /* The loop waits for slow while the calls of fp_kernel of the previous iterations go on: without a stall the next
    * call would start out of phase, so the loop stalls fp_kernel during the waits (and at II=4 also in a pattern) */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_CALLEE_WAIT)
#pragma HLS pipeline II=6
#elif defined(LP_CALLEE_WAIT_II4)
#pragma HLS pipeline II=4
#endif
      acc += fp_kernel(in + j, a, n - j) + slow(a + (j >> 2));
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_ARG)
   /* the result of slow is an argument of the call: the waits freeze the calls of the previous iterations in the
    * middle of a stage, at II=3 at step 2 */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=3
      acc += fp_kernel(in + j, slow(a + (j >> 2)) + a, n - j);
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_AFTER)
   /* slow waits for the result of the call: at II=14 the call has ended when the loop waits, so fp_kernel is not
    * stalled */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=14
      acc += slow(fp_kernel(in + j, a, n - j) + 1) * (a + j);
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_UNSTALLABLE)
   /* the loop cannot stall two_kernel, which calls fp_kernel, and every II has a wait while a call of it runs or cannot
    * be scheduled: the error says why, also when the last II tried cannot be scheduled */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline
      acc += two_kernel(in + j, a, n - j) + fp_kernel(in + j, a + j, n) + slow(a + (j >> 2));
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_TWO)
   /* two calls per iteration: the loop cannot stall fp_kernel in a pattern, but at II=6 it stalls it in the waits */
   int acc = 0;
   for(int j = 0; j < N; j += 2 * CHUNK)
   {
#pragma HLS pipeline II=6
      acc += fp_kernel(in + j, a, n - j) + fp_kernel(in + j + CHUNK, a, n - j - CHUNK) + slow(a + (j >> 3));
   }
   return acc;
#elif defined(LP_CALLEE_STORE)
   /* the frozen function writes memory: each write is done once, also when a stall falls on it. Nothing reads out[]
    * here, otherwise each call would have to wait for the end of the previous one */
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=6
      fp_store(out + j, (a * j) * a + n, j);
   }
   return a;
#elif defined(LP_CALLEE_NESTED)
   /* the outer loop enters the loop that stalls fp_kernel many times: every time the calls must start in phase, and for
    * some values of n the loop has no iterations */
   int acc = 0;
   for(int k = 0; k < 4; ++k)
   {
      for(int j = k * CHUNK; j < n; j += CHUNK)
      {
#pragma HLS pipeline II=4
         acc += fp_kernel(in + j, a + k, n - j);
      }
      acc ^= k;
   }
   return acc;
#elif defined(LP_CALLEE_CALLERS)
   /* the three functions together stall fp_kernel at more steps than each of them: all the steps must be known when it
    * is synthesized again */
   return loop_caller_ii4(in, a, n) + loop_caller_ii5(in, a, n) + wait_caller(in, a, n);
#elif defined(LP_CALLEE_CONDITIONAL)
   /* some iterations do not call fp_kernel, while the stall pattern goes on */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#pragma HLS pipeline II=4
      if((j ^ a) & CHUNK)
      {
         acc += fp_kernel(in + j, a, n - j);
      }
      else
      {
         acc ^= j;
      }
   }
   return acc;
#elif defined(LP_CALLEE_SHARED_READ)
   /* The loop reads in[] while fp_kernel reads it through the same memory bus: the load of the loop must not fall in
    * the same cycle modulo II as those of fp_kernel, which a stall (LP_CALLEE_II4) and the step that registers the
    * inputs delay. With LP_CALLEE_WAIT the loop also waits for slow. The two never read the same element, which would
    * hide two loads in the same cycle */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
#if defined(LP_CALLEE_II4)
#pragma HLS pipeline II=4
#endif
      acc += fp_kernel(in + j, a, n - j) + (in[(j + 17) & (N - 1)] + j);
#if defined(LP_CALLEE_WAIT)
      acc += slow(a + (j >> 2));
#endif
   }
   return acc;
#elif defined(LP_CALLEE_SHARED_TWO)
   /* fp_kernel and fp_pair read in[] through the same memory bus: their loads must not fall in the same cycle modulo
    * II */
   int acc = 0;
   for(int j = 0; j < N; j += CHUNK)
   {
      acc += fp_kernel(in + j, a, n - j) ^ fp_pair(in + j, a);
   }
   return acc;
#elif defined(LP_CALLEE_SHARED_STRAIGHT)
   /* outside loops, each load gives the address of the next one, so they are spread over the cycles of the call */
   const int acc = fp_kernel(in, a, n);
   const int x = in[a & (N - 1)];
   const int y = in[(x + a) & (N - 1)];
   const int z = in[(y + a) & (N - 1)];
   return acc ^ (x + 3 * y + 5 * z);
#elif defined(LP_CALLEE_SHARED_INSTANCES)
   /* With two instances of fp_kernel (-Cfp_kernel=2) the calls can start less than 3 cycles apart: the loads of an
    * instance must not fall in the same cycle as those of the other one */
   return fp_kernel(in, a, n) ^ (fp_kernel(in + 9, n + 5, n - 1) * 7);
#elif defined(LP_CALLEE_SHARED_NESTED)
   /* fp_outer uses the bus only in one cycle out of 2, although its call of fp_inner lasts longer: the II stays 2 */
   int acc = 0;
   for(int j = 0; j < N; ++j)
   {
#pragma HLS pipeline II=2
      acc += fp_outer(in, a + j) ^ in[j];
   }
   return acc;
#elif defined(LP_CALLEE_SHARED_LOCAL)
   /* The loop reads its arrays directly, and fp_chase reads them through the bus. With --memory-ctrl-type=D11 the
    * requests of fp_chase reach the bus one cycle later, also when the loop stalls it */
   int x[N], y[N];
   for(int j = 0; j < N; ++j)
   {
      x[j] = in[j] + a;
      y[j] = in[j] * a;
   }
   int acc = 0;
   for(int j = 0; j < N; ++j)
   {
      acc += fp_chase(((j * n) & 2) ? x : y, a + j) ^ x[j];
      acc ^= y[(j * 3) & (N - 1)] + x[(j * 5 + 1) & (N - 1)];
   }
   return acc;
#elif defined(LP_CALLEE_PRIVATE_READ)
   /* t[] has a memory of its own, not on the bus that fp_dense keeps busy: the II stays 2 */
   static const int t[8] = {3, -7, 12, 5, -1, 9, -20, 4};
   int acc = 0;
   for(int j = 0; j < N; ++j)
   {
#pragma HLS pipeline II=2
      acc += fp_dense(in, t[(j ^ a) & 7] + n);
   }
   return acc;
#elif defined(LP_CALLEE_PROXY_READ)
   /* shared[] has ports of its own, that fp_dense does not use: the II stays 2 */
   for(int j = 0; j < N; ++j)
   {
      shared[j] = in[j] ^ (a + j);
   }
   int acc = other(n);
   for(int j = 0; j < N; ++j)
   {
#pragma HLS pipeline II=2
      acc += fp_dense(in, shared[j] + j);
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_FUNCTION_READ)
   /* fp_gap goes on while wait_reader waits, so its last load can come in a cycle that is free without the wait: the
    * load of wait_reader must come after it */
   int acc = 0;
   for(int j = 0; j < 8; ++j)
   {
      acc = acc * 3 + wait_reader(in, a + j, n + j);
   }
   return acc;
#elif defined(LP_CALLEE_WAIT_II1_READ)
   /* nothing freezes fp_one while the loop waits for slow: its load must not meet the one of the loop */
   int acc = 0;
   for(int j = 0; j < N; ++j)
   {
      const int s = slow(a + (j >> 1));
      acc += fp_one(in, a + j, j + n) ^ (in[(s + j) & (N - 1)] * 3 + s);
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
