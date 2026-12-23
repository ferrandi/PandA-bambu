/* #pragma HLS pipeline syntax and II value: bare pragma, II=N, spelling variants, malformed arguments.
 * The variant is selected with --extra-cc-options=-DLP_<variant>; pragmas do not expand macros, so every variant is
 * spelled out. Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

extern "C" int lp_sum(const int in[N], int a, int n)
{
#if defined(LP_FN_BAD_II)
   /* Function pipelining with an II expression that names nothing: an error, not a front-end crash. */
#pragma HLS pipeline II=abc
#endif
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_AUTO)
#pragma HLS pipeline
#elif defined(LP_II2)
#pragma HLS pipeline II=2
#elif defined(LP_II3)
   /* II is case-insensitive and spaces around '=' are allowed */
#pragma HLS pipeline ii = 3
#elif defined(LP_TWO_II)
   /* only one II clause */
#pragma HLS pipeline II=2 II=3
#elif defined(LP_NOT_DECIMAL_II)
#pragma HLS pipeline II=2.5
#endif
      acc += in[i] * a + 3;
   }
   return acc;
}
