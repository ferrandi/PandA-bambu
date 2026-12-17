/* Which loop #pragma HLS pipeline applies to: the innermost loop whose body contains it, at most one pragma per loop.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_binding.cpp. */
#define N 32

extern "C" int lp_nested(const int in[N], int n, int m)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_OUTER)
      /* the inner loop has a variable trip count: it cannot be fully unrolled, so the outer request is ignored with a
       * warning and the inner loop keeps its own pragma */
#pragma HLS pipeline
#endif
      for(int j = 0; j < m; ++j)
      {
#pragma HLS pipeline II=2
         acc += in[i * m + j] ^ j;
      }
      acc = acc * 3;
   }
   return acc;
}

/* The loops nested in a pipelined loop are fully unrolled; one with an unroll pragma of its own keeps it: the outer
 * request is then ignored with a warning, and the inner loop, innermost and single-block, is pipelined on its own */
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
