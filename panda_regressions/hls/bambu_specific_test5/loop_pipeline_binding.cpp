/* Which loop #pragma HLS pipeline applies to: the innermost loop whose body contains it, at most one pragma per loop.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_binding.cpp. */
#define N 32

extern "C" int lp_nested(const int in[N], int n, int m)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_OUTER)
   /* the outer loop of a nest cannot be pipelined */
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
