// Two pointer walks: one over a partitioned array, one over an array that is not partitioned. Only the
// first must be rewritten; the second is left exactly as it is.
#define N 16

__attribute__((noinline)) void fill(int res[N], const int data[N])
{
#pragma HLS INLINE off
   for(int i = 0; i < N; i++)
      *(res++) = data[i] * 2;
}

__attribute__((noinline)) void copy(int dst[N], const int data[N])
{
#pragma HLS INLINE off
   for(int i = 0; i < N; i++)
      *(dst++) = data[i] + 1;
}

void top(const int data[N], int out[N], int other[N])
{
   int res[N];
#pragma HLS ARRAY_PARTITION variable = res cyclic factor = 2 dim = 1
   fill(res, data);
   copy(other, data);
   for(int i = 0; i < N; i++)
      out[i] = res[i] + i;
}
