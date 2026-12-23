/* A function pipelined with II>1 reads its arguments also in the cycles after its start: an INPUT_HOLD keeps each one.
 * The arguments have different widths, one bit included, because their VHDL types are not all std_logic_vector.
 * The straight-line calls get different values, so a wrong or missing hold changes the result.
 * Testbench: tb_vhdl_input_hold.cpp, the result is checked against the C execution by the co-simulation. */

/* Not inlined, so that it stays a pipelined function */
extern "C" __attribute__((noinline)) int hold_kernel(const int in[4], int a, unsigned b, bool c, long long d)
{
#pragma HLS pipeline II=2
   int acc = 0;
   for(int i = 0; i < 4; ++i)
   {
      acc += in[i] * a + static_cast<int>(b >> i);
   }
   return (c ? acc : -acc) + static_cast<int>(d >> 7);
}

extern "C" int hold_top(const int in[8], int a, unsigned b, long long d)
{
   return hold_kernel(in, a, b, a < 0, d) + hold_kernel(in + 4, a * 3 - 1, b ^ 0xF0F0F0F0U, a > 4, d * 5);
}
