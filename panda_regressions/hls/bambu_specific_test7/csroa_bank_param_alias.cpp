// A whole partitioned array and a pointer to one of its elements passed to the same call: a bank
// parameter of `a` and `e` reach the same cell, so the bank parameters must not be noalias. With
// noalias the -O2 pipeline forwards a[1] = 7 past *e = v and returns 7 instead of v.
#define N 8
__attribute__((noinline)) static int pair(int a[N], int* e, int v)
{
#pragma HLS ARRAY_PARTITION variable = a cyclic factor = 2 dim = 1
   a[1] = 7;
   *e = v;
   return a[1];
}
int top(const int data[N])
{
   int a[N];
   for(int i = 0; i < N; i++)
      a[i] = data[i];
   return pair(a, &a[1], data[0]) + a[3];
}
