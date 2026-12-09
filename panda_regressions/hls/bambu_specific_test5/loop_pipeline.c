#define N 32

/* The lp_sum pragma variant is selected with --extra-cc-options=-DLP_<variant>.
 * Pragmas do not expand macros, so every variant is spelled out. */
int lp_sum(const int in[N], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_AUTO)
#pragma HLS loop_pipeline
#elif defined(LP_II2)
#pragma HLS loop_pipeline II=2
#elif defined(LP_II3)
#pragma HLS loop_pipeline ii = 3
#elif defined(LP_II_BIG)
#pragma HLS loop_pipeline II=64
#endif
      acc += in[i] * a + 3;
   }
   return acc;
}

int lp_nested(const int in[N], int n, int m)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_OUTER)
#pragma HLS loop_pipeline
#endif
      for(int j = 0; j < m; ++j)
      {
#pragma HLS loop_pipeline II=2
         acc += in[i * m + j] ^ j;
      }
      acc = acc * 3;
   }
   return acc;
}

int lp_two_loops(const int in[N], int n)
{
   int s = 0, p = 1;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS loop_pipeline II=2
      s += in[i];
   }
   for(int i = 0; i < n; ++i)
   {
#pragma HLS loop_pipeline II=3
      p += (in[i] ^ s) * 3;
   }
   return p;
}

/* Negative cases: lp_branchy keeps a multi-BB loop body, lp_short is too short for pipelining to help. */
int __attribute__((noinline)) lp_helper(int x)
{
   return x * x + 1;
}

int lp_branchy(const int in[N], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_MULTI_BB)
#pragma HLS loop_pipeline
#endif
      if(in[i] == a)
         break;
      if(in[i] > 0)
         acc += lp_helper(in[i]);
   }
   return acc;
}

int lp_short(int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_USELESS_AUTO)
#pragma HLS loop_pipeline
#elif defined(LP_USELESS_II1)
#pragma HLS loop_pipeline II=1
#endif
      acc ^= a + i;
   }
   return acc;
}

#if defined(LP_OUTSIDE)
/* Negative case: the pragma is not inside any loop. */
int lp_outside(const int in[N], int n)
{
   int acc = 0;
#pragma HLS loop_pipeline II=2
   for(int i = 0; i < n; ++i)
      acc += in[i];
   return acc;
}
#endif
