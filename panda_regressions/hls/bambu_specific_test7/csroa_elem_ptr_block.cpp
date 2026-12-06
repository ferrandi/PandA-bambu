// e = &loc[1] with loc block-partitioned in two: e[0], e[1], e[2] are loc[1..3], all in bank 0
// and contiguous there, so the pointer into that single bank reaches them.
#define N 8
__attribute__((noinline)) static int pair(int x[N], const int* e)
{
#pragma HLS ARRAY_PARTITION variable = x cyclic factor = 2 dim = 1
   return x[0] - x[1] + e[0] + 10 * e[1] + 100 * e[2];
}
int top(const int data[2 * N])
{
   int x[N];
   int loc[N];
#pragma HLS ARRAY_PARTITION variable = loc block factor = 2 dim = 1
   for(int i = 0; i < N; i++)
   {
      x[i] = data[i];
      loc[i] = data[i + N];
   }
   return pair(x, &loc[1]);
}
