//
// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_cond_struct.h"

#include <cstdio>

int main()
{
   ac_channel<pixel_t> in;
   ac_channel<result_t> out;
   elem_t values[COND_STRUCT_ITERATIONS][2];
   for(unsigned i = 0; i < COND_STRUCT_ITERATIONS; ++i)
   {
      for(unsigned c = 0; c < 2; ++c)
      {
         values[i][c] = (i >= 2 && i < COND_STRUCT_ITERATIONS - 2) ? elem_t((int(i * 5 + c * 3) % 11) - 5) : elem_t(0);
      }
      if(i >= 2 && i < COND_STRUCT_ITERATIONS - 2)
      {
         pixel_t p;
         p.data[0] = values[i][0];
         p.data[1] = values[i][1];
         in.write(p);
      }
   }

   cond_struct(in, out);

   int errors = 0;
   int outputs = 0;
   acc_t acc[2] = {0, 0};
   for(unsigned i = 0; i < COND_STRUCT_ITERATIONS; ++i)
   {
      acc[0] += values[i][0];
      acc[1] += values[i][1];
      if((i & 3) != 3)
      {
         continue;
      }
      if(!out.available(1))
      {
         printf("missing output %d\n", outputs);
         return 1;
      }
      const result_t r = out.read();
      const elem_t expected[4] = {elem_t(acc[0]), elem_t(acc[1]), elem_t(acc[0] - acc[1]), values[i][0]};
      for(unsigned f = 0; f < 4; ++f)
      {
         if(r.data[f] != expected[f])
         {
            printf("output %d field %u: got %f, expected %f\n", outputs, f, double(r.data[f]), double(expected[f]));
            ++errors;
         }
      }
      ++outputs;
   }
   if(out.available(1) || in.available(1))
   {
      printf("unexpected channel contents left\n");
      ++errors;
   }
   printf("%d outputs, %d errors\n", outputs, errors);
   return errors != 0;
}
