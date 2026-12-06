// e = &loc[1] points into the odd bank of loc (cyclic, factor 2), but e[1] is loc[2], in the even
// bank: no pointer into one bank reaches it, and the bank's next cell is loc[3]. CSROA has to stop.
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
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 2 dim = 1
   for(int i = 0; i < N; i++)
   {
      x[i] = data[i];
      loc[i] = data[i + N];
   }
   return pair(x, &loc[1]);
}
