#define NP 8
#define NO 4
#ifdef __BAMBU__
#define UNROLL_PRE _Pragma("clang loop unroll(full)")
#define UNROLL
#else
#define UNROLL_PRE
#define UNROLL _Pragma("HLS UNROLL")
#endif

__attribute__((noinline)) void conv(const int data[NP * NO], int res[NP * NO])
{
#pragma HLS INLINE off
PartitionLoop:
   for(int p = 0; p < NP; p++)
   {
      int acc[NO];
#pragma HLS ARRAY_PARTITION variable = acc complete
      UNROLL_PRE
      for(int o = 0; o < NO; o++)
      {
         UNROLL
         acc[o] = data[p * NO + o] * 3 + 1;
      }
Result:
      UNROLL_PRE
      for(int o = 0; o < NO; o++)
      {
         UNROLL
         *(res++) = acc[o];
      }
   }
}

void top(const int data[NP * NO], int out[NP * NO])
{
   int res[NP * NO];
#pragma HLS ARRAY_PARTITION variable = res complete dim = 0
   conv(data, res);
   for(int i = 0; i < NP * NO; i++)
      out[i] = res[i] + i;
}
