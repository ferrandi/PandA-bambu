/* Which loop #pragma HLS pipeline applies to: the innermost loop whose body contains it, at most one pragma per loop.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_binding.cpp. */
#define N 32

extern "C" int lp_nested(const int in[N], int n, int m)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_OUTER) || defined(LP_INNER_BARE)
      /* the inner loop has a variable trip count: it cannot be fully unrolled, so the outer request is an error */
#pragma HLS pipeline
#endif
      for(int j = 0; j < m; ++j)
      {
#if defined(LP_INNER_BARE)
         /* the same request as the outer loop: the error cannot tell it from a loop split by the compiler */
#pragma HLS pipeline
#else
#pragma HLS pipeline II=2
#endif
         acc += in[i * m + j] ^ j;
      }
      acc = acc * 3;
   }
   return acc;
}

/* The loops nested in a pipelined loop are fully unrolled; one with an unroll pragma of its own keeps it, and the outer
 * request is then an error */
extern "C" int lp_nest_const(const int in[N], int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline
#if defined(LP_INNER_ROLLED)
#pragma clang loop unroll(disable)
#endif
      for(int j = 0; j < 4; ++j)
      {
         acc += in[i * 4 + j] * (j + 1);
      }
   }
   return acc;
}

/* A pipelined loop alone in the body of its outer loop: from LLVM 16 the compiler merges the two loops into one, and
 * the request moves to the merged loop (tested in bambu_specific_test7, which runs clang 16 and 19) */
extern "C" int lp_perfect_nest(const int in[N])
{
   int acc = 0;
   for(int i = 0; i < 4; ++i)
   {
      for(int j = 0; j < 8; ++j)
      {
#pragma HLS pipeline II=2
         acc += in[i * 8 + j] * (j + 3);
      }
   }
   return acc;
}

/* The counters are updated on two paths: the compiler splits the loop into a loop nest, so the request is an error
 * (tested in bambu_specific_test7, which runs clang 16 and 19) */
extern "C" int lp_split_counter(const int in[N], int n)
{
   static int x = 0, y = 0;
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=1
      if(x > 1 && y > 1)
      {
         acc += in[i];
      }
      if(x + 1 == 4)
      {
         x = 0;
         y = y + 1 == 4 ? 0 : y + 1;
      }
      else
      {
         x = x + 1;
      }
   }
   return acc;
}

extern "C" int lp_two_loops(const int in[N], int n)
{
   int s = 0, p = 1;
#if defined(LP_DUPLICATE_UNBRACED)
   for(int i = 0; i < n; ++i)
#pragma HLS pipeline II=2
#pragma HLS pipeline II=3
      s += in[i];
#else
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=2
#if defined(LP_DUPLICATE)
#pragma HLS pipeline II=3
#endif
      s += in[i];
   }
#endif
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=3
      p += (in[i] ^ s) * 3;
   }
   return p;
}
