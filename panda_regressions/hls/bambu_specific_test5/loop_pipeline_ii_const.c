/* #pragma HLS pipeline II=<const int variable> in C, where the variable is not a constant expression.
 * Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

static const int reuse_factor = 3;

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
