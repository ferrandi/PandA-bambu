#ifndef NP
#define NP 1
#endif
#define N 4
__attribute__((noinline)) static void fill(const int data[16], int buffer[NP][N], unsigned p)
{
   for(int j = 0; j < NP; j++)
      for(int i = 0; i < N; i++)
         buffer[j][i] = data[(p * N + i + j) % 16];
}
int top(const int data[16])
{
   int buf[NP][N];
#pragma HLS ARRAY_PARTITION variable = buf complete dim = 0
   int s = 0;
   for(unsigned p = 0; p < 4; p++)
   {
      fill(data, buf, p);
      for(int j = 0; j < NP; j++)
         for(int i = 0; i < N; i++)
            s += buf[j][i];
   }
   return s;
}
