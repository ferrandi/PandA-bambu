// e = &loc[k], k known only at run time, loc block-partitioned: the callee reads e[1], which may
// sit in the next bank. A pointer into one bank chosen at run time cannot reach it: CSROA has to stop.
#define N 8
__attribute__((noinline)) static int pair(int x[N], const int* e)
{
#pragma HLS ARRAY_PARTITION variable = x cyclic factor = 2 dim = 1
   return x[0] + e[0] + e[1];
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
   return pair(x, &loc[data[0] & 3]);
}
