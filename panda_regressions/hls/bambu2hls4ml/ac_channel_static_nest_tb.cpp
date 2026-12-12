// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_static_nest.h"

#include <cstdio>

int main()
{
   unsigned total = 0;
   int errors = 0;
   for(unsigned call = 0; call < 2; ++call)
   {
      ac_channel<elem_t> in;
      ac_channel<elem_t> out;
      const unsigned n = STATIC_NEST_ROWS * STATIC_NEST_COLS;
      for(unsigned i = 0; i < n; ++i)
      {
         in.write(elem_t((i * 37 + 11 + call * 101) % 251));
      }
      static_nest(in, out);
      for(unsigned i = 0; i < n; ++i)
      {
         const unsigned x = (i * 37 + 11 + call * 101) % 251;
         total = total + x;
         const elem_t expected = elem_t(x * x * 3 + total);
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
