// The *(res++) loop is in a function that is not inlined: `res` is partitioned only because the
// caller passes it a partitioned array, so the rewrite has to follow the diffusion of the scheme.
#define N 16

__attribute__((noinline)) void fill(int res[N], const int data[N])
{
#pragma HLS INLINE off
   for(int i = 0; i < N; i++)
      *(res++) = data[i] * 2 + 1;
}

void top(const int data[N], int out[N])
{
   int res[N];
#pragma HLS ARRAY_PARTITION variable = res cyclic factor = 2 dim = 1
   fill(res, data);
   for(int i = 0; i < N; i++)
      out[i] = res[i] + i;
}
