/* #pragma HLS pipeline II=<integer constant expression> in the body of an OpenMP region */
constexpr int K = 1;

extern "C" void lp_omp(const int* in, int* out, int a)
{
#pragma omp parallel for num_threads(2)
   for(int j = 0; j < 4; ++j)
   {
      int acc = 0;
      for(int i = 0; i < 8; ++i)
      {
#pragma HLS pipeline II = K + 1
         acc += in[j * 8 + i] * a + 3;
      }
      out[j] = acc;
   }
}
