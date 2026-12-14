/* Second file of loop_pipeline_two_files.cpp */
#define N 32

int lp_part(const int in[N], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=2
      acc += in[i] * a + 3;
   }
   return acc;
}
