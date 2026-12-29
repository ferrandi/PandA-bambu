/* Nine functions pipelined with different IIs, called by the same loop. The loop stalls them, so its II does not need
   to be a multiple of theirs. The loop cannot stall them with LP_MULTIPLE_TWICE, which calls each of them twice, and
   with multi-proc-fsm=1. Then its II must be a multiple of all of them, but their least common multiple, 5354228880,
   does not fit 32 bits: without the pragma the loop is not pipelined and the result is correct; with
   LP_MULTIPLE_PRAGMA it is an error.
   Testbench: tb_function_pipeline_phase.cpp, the result is checked against the C execution by the co-simulation. */

extern "C" __attribute__((noinline)) unsigned f1(unsigned a, unsigned b)
{
#pragma HLS pipeline II=16
#pragma HLS unroll
   for(unsigned i = 0; i < 9; ++i)
   {
      a = a * (b + i) + 1;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f2(unsigned a, unsigned b)
{
#pragma HLS pipeline II=9
#pragma HLS unroll
   for(unsigned i = 0; i < 7; ++i)
   {
      a = a * (b + i) + 2;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f3(unsigned a, unsigned b)
{
#pragma HLS pipeline II=5
#pragma HLS unroll
   for(unsigned i = 0; i < 5; ++i)
   {
      a = a * (b + i) + 3;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f4(unsigned a, unsigned b)
{
#pragma HLS pipeline II=7
#pragma HLS unroll
   for(unsigned i = 0; i < 6; ++i)
   {
      a = a * (b + i) + 4;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f5(unsigned a, unsigned b)
{
#pragma HLS pipeline II=11
#pragma HLS unroll
   for(unsigned i = 0; i < 7; ++i)
   {
      a = a * (b + i) + 5;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f6(unsigned a, unsigned b)
{
#pragma HLS pipeline II=13
#pragma HLS unroll
   for(unsigned i = 0; i < 8; ++i)
   {
      a = a * (b + i) + 6;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f7(unsigned a, unsigned b)
{
#pragma HLS pipeline II=17
#pragma HLS unroll
   for(unsigned i = 0; i < 9; ++i)
   {
      a = a * (b + i) + 7;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f8(unsigned a, unsigned b)
{
#pragma HLS pipeline II=19
#pragma HLS unroll
   for(unsigned i = 0; i < 10; ++i)
   {
      a = a * (b + i) + 8;
   }
   return a;
}

extern "C" __attribute__((noinline)) unsigned f9(unsigned a, unsigned b)
{
#pragma HLS pipeline II=23
#pragma HLS unroll
   for(unsigned i = 0; i < 11; ++i)
   {
      a = a * (b + i) + 9;
   }
   return a;
}

extern "C" unsigned fp_top(unsigned a, unsigned b)
{
   unsigned acc = 0;
   for(unsigned i = 0; i < 4; ++i)
   {
#if defined(LP_MULTIPLE_PRAGMA)
#pragma HLS pipeline
#endif
      const unsigned x = a + i;
      acc += f1(x, b) ^ f2(x, b) ^ f3(x, b) ^ f4(x, b) ^ f5(x, b) ^ f6(x, b) ^ f7(x, b) ^ f8(x, b) ^ f9(x, b);
#if defined(LP_MULTIPLE_TWICE)
      acc ^= f1(b, x) ^ f2(b, x) ^ f3(b, x) ^ f4(b, x) ^ f5(b, x) ^ f6(b, x) ^ f7(b, x) ^ f8(b, x) ^ f9(b, x);
#endif
   }
   return acc;
}
