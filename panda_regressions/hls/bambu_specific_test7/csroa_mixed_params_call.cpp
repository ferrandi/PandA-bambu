// A partitioned callee also taking a plain element pointer: only the partitioned parameter may be
// expanded into banks, the dynamically indexed element pointer must go through the per-bank phi.
#define N 4
__attribute__((noinline)) static int scale(int a[N], const int* e)
{
#pragma HLS ARRAY_PARTITION variable = a complete dim = 1
   int s = 0;
   for(int i = 0; i < N; i++)
      s += a[i] * *e;
   return s;
}
int top(const int data[2 * N])
{
   int x[N];
   int loc[N];
#pragma HLS ARRAY_PARTITION variable = loc complete dim = 1
   for(int i = 0; i < N; i++)
   {
      x[i] = data[i];
      loc[i] = data[i + N];
   }
   return scale(x, &loc[data[0] & (N - 1)]);
}
