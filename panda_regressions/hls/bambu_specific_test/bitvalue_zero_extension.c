/**
 * Test: the zeros introduced by an unsigned right shift or by a conversion to
 * a wider unsigned type are not don't care bits (issue #375).
 *
 * In each function only a few low bits of a value are used, so the bit value
 * analysis marks the other ones as don't care and leaves one of them in front.
 * It then took the bits added by the shift or by the conversion for don't cares
 * too, and the operations that merge them with other values lost their high
 * bits.
 */
#include <stdint.h>

static const uint32_t crc_table[8] = {0, 320, 2, 320, 4, 320, 6, 320};
static const uint32_t offset_table[4] = {0xABCD1234U, 0x7U, 0x3FFFFFFFU, 0x100U};

uint32_t shift_xor(uint32_t state, uint8_t a, uint8_t b, uint8_t c, uint8_t d) __attribute__((noinline));
uint32_t shift_select(uint32_t a, uint8_t sel) __attribute__((noinline));
uint32_t widen_select(uint32_t a, uint8_t sel) __attribute__((noinline));

uint32_t shift_xor(uint32_t state, uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
   state = (state >> 8) ^ crc_table[(state ^ a) & 5];
   state = (state >> 8) ^ crc_table[(state ^ b) & 5];
   state = (state >> 8) ^ crc_table[(state ^ c) & 5];
   state = (state >> 8) ^ crc_table[(state ^ d) & 5];
   return state;
}

uint32_t shift_select(uint32_t a, uint8_t sel)
{
   const uint32_t value = (sel & 1) ? a >> 8 : 0xFFFFFF05U;
   return (value >> 24) + offset_table[value & 3];
}

uint32_t widen_select(uint32_t a, uint8_t sel)
{
   const uint64_t value = (sel & 1) ? (uint64_t)a : 0xFFFFFFFFFFFFFF05ULL;
   return (uint32_t)(value >> 32) + offset_table[value & 3];
}

int main()
{
   if(shift_xor(0xFFFFFFFFU, 6, 200, 5, 5) != 0x141U || shift_xor(0x12345678U, 1, 2, 1, 5) != 0x140U)
   {
      return 1;
   }
   if(shift_select(0x89ABCDEFU, 1) != 0x7U || shift_select(0x89ABCDEFU, 0) != 0x106U)
   {
      return 1;
   }
   if(widen_select(0x89ABCDEEU, 1) != 0x3FFFFFFFU || widen_select(0x89ABCDEEU, 0) != 0x6U)
   {
      return 1;
   }
   return 0;
}
