/* Scheduler outcome of a #pragma HLS pipeline request: errors when it cannot be honoured or II >= maxII, warnings when
 * the bare pragma is useless (the plain schedule is kept) or a tool option excludes the loop. The variant is selected
 * with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_sum.cpp (lp_sum), inline values (lp_short). */
#define N 32

extern "C" int lp_sum(const int in[N], int a, int n)
{
   int acc = 0;
#if defined(LP_BREAK_UNBRACED)
   /* break must still exit the loop: rejected exactly like the braced body (multi-block body or no schedule at II=2,
    * depending on the options), not miscompiled. */
   for(int i = 0; i < n; ++i)
#pragma HLS pipeline II=2
      if(in[i] == a)
         break;
      else
         acc += in[i] * a + 3;
#else
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_II2)
#pragma HLS pipeline II=2
#elif defined(LP_II_BIG)
#pragma HLS pipeline II=64
#endif
      acc += in[i] * a + 3;
   }
#endif
   return acc;
}

/* lp_branchy keeps a multi-block loop body, lp_short is too short for pipelining to help. */
static int __attribute__((noinline)) lp_helper(int x)
{
   return x * x + 1;
}

extern "C" int lp_branchy(const int in[N], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_MULTI_BB)
#pragma HLS pipeline
#endif
      if(in[i] == a)
         break;
      if(in[i] > 0)
         acc += lp_helper(in[i]);
   }
   return acc;
}

extern "C" int lp_short(int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_USELESS_AUTO)
#pragma HLS pipeline
#elif defined(LP_USELESS_II1)
#pragma HLS pipeline II=1
#endif
      acc ^= a + i;
   }
   return acc;
}
