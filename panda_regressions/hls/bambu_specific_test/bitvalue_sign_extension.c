/**
 * Test: the sign of a 32 bit value is not a don't care bit when only the bits
 * added by its extension to 64 bits are used.
 *
 * The backward bit value analysis dropped these bits without looking at them,
 * so all the bits of the extended value were don't cares and the generated
 * hardware did not read it.
 */
#include <stdint.h>

int64_t sign_select(int32_t a, int32_t b, uint8_t sel) __attribute__((noinline));
uint32_t sign_nested_select(int32_t a, uint16_t b, int16_t c, uint8_t sel) __attribute__((noinline));

int64_t sign_select(int32_t a, int32_t b, uint8_t sel)
{
   const int64_t value = (sel & 1) ? (int64_t)a : 0x1234567800000001LL;
   return (value >> 32) * b + (value >> 41);
}

uint32_t sign_nested_select(int32_t a, uint16_t b, int16_t c, uint8_t sel)
{
   const int32_t inner = (sel & 1) ? a : (int32_t)b;
   const int64_t value = (sel & 2) ? (int64_t)inner : (int64_t)c;
   return (uint32_t)(value >> 48);
}

int main()
{
   if(sign_select(-5, 7, 1) != -8 || sign_select(5, 7, 1) != 0 || sign_select(-5, 2, 0) != 0x2471C71BLL)
   {
      return 1;
   }
   if(sign_nested_select(-5, 0xFFFF, 1, 3) != 0xFFFFFFFFU || sign_nested_select(5, 0xFFFF, -1, 3) != 0 ||
      sign_nested_select(-5, 0xFFFF, -1, 2) != 0 || sign_nested_select(5, 0xFFFF, -1, 1) != 0xFFFFFFFFU)
   {
      return 1;
   }
   return 0;
}
