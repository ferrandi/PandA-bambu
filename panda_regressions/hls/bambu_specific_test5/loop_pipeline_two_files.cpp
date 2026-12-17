/* #pragma HLS pipeline in a multi-source design, compiled through LTO: the pragma is in the second file,
 * loop_pipeline_two_files_b.cpp, and is bound to its loop before the link. Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

int lp_part(const int in[N], int a, int n);

extern "C" int lp_sum(const int in[N], int a, int n)
{
   return lp_part(in, a, n);
}
