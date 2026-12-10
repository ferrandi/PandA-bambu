// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_moving_average.h"

#include <cstdio>

int main()
{
   // The window starts empty (a zero-initialized static) and keeps its contents across the calls.
   unsigned history[MOVING_AVERAGE_DEPTH + 2 * MOVING_AVERAGE_ITERATIONS] = {0};
   unsigned n = MOVING_AVERAGE_DEPTH;
   int errors = 0;
   for(unsigned call = 0; call < 2; ++call)
   {
      ac_channel<elem_t> in;
      ac_channel<elem_t> out;
      for(unsigned i = 0; i < MOVING_AVERAGE_ITERATIONS; ++i)
      {
         in.write(elem_t((i * 37 + 11 + call * 101) % 251));
      }
      moving_average(in, out);
      for(unsigned i = 0; i < MOVING_AVERAGE_ITERATIONS; ++i)
      {
         history[n] = (i * 37 + 11 + call * 101) % 251;
         unsigned sum = 0;
         for(unsigned k = 0; k < MOVING_AVERAGE_DEPTH; ++k)
         {
            sum += history[n - k];
         }
         ++n;
         const elem_t expected = elem_t(sum / MOVING_AVERAGE_DEPTH);
         const elem_t got = out.read();
         if(got != expected)
         {
            printf("call %u, output %u: got %u, expected %u\n", call, i, got.to_uint(), expected.to_uint());
            ++errors;
         }
      }
   }
   printf("%d errors\n", errors);
   return errors != 0;
}
