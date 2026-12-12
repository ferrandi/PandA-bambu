// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "implicit_copy_noinline.h"

#include <cstdio>

int main()
{
   pack in, out;
   for(int i = 0; i < 4; ++i)
   {
      in.data[i] = ac_fixed<16, 6, true>(i * 3 - 5) / 4;
      out.data[i] = 0;
   }
   implicit_copy_noinline(&in, &out);
   int errors = 0;
   for(int i = 0; i < 4; ++i)
   {
      ac_fixed<16, 6, true> expected = in.data[i];
      if(i == 0)
      {
         expected += 1;
      }
      if(out.data[i] != expected)
      {
         printf("data[%d]: %f, expected %f\n", i, out.data[i].to_double(), expected.to_double());
         ++errors;
      }
   }
   return errors;
}
