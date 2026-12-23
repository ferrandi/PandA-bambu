/* #pragma HLS pipeline II=<const int variable> in C, where the variable is not a constant expression. The variant is
 * selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

#if defined(LP_LARGE_SHIFT)
/* 3 only if the shift by 32 bits gives 0: an error */
static const unsigned reuse_factor = (2u << 32) + 3;
#elif defined(LP_OVERFLOW)
/* the same for a signed overflow, in the initializer of another variable */
static const int overflow = 2147483647 + 2147483647 + 4;
static const int reuse_factor = overflow + 1;
#else
static const int reuse_factor = 3;
#endif

int lp_sum(const int in[N], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=reuse_factor
      acc += in[i] * a + 3;
   }
   return acc;
}
