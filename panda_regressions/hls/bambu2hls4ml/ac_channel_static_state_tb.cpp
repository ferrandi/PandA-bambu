// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_static_state.h"

#include <cstdio>

int main()
{
   unsigned col = 0;
   unsigned row = 0;
   unsigned odd = 0;
   int errors = 0;
   for(unsigned call = 0; call < 2; ++call)
   {
      ac_channel<elem_t> in;
      ac_channel<elem_t> out;
      elem_t values[STATIC_STATE_ITERATIONS];
      for(unsigned i = 0; i < STATIC_STATE_ITERATIONS; ++i)
      {
         values[i] = elem_t((i * 37 + 11 + call * 101) % 251);
         in.write(values[i]);
      }
      static_state(in, out);
      for(unsigned i = 0; i < STATIC_STATE_ITERATIONS; ++i)
      {
         const unsigned x = values[i].to_uint();
         const unsigned z = x * x * (col + 1) + row * 3 + odd;
         const elem_t got = out.read();
         if(got != elem_t(z))
         {
            printf("call %u, output %u: got %u, expected %u\n", call, i, got.to_uint(), elem_t(z).to_uint());
            ++errors;
         }
         if(x & 1)
         {
            odd = odd + 1;
         }
         if(col + 1 == STATIC_STATE_WIDTH)
         {
            col = 0;
            row = row + 1;
         }
         else
         {
            col = col + 1;
         }
      }
   }
   printf("%d errors\n", errors);
   return errors != 0;
}
