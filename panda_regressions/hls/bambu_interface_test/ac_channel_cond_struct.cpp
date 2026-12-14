// A stream loop that reads its input only on some iterations (as a padded convolution does) and writes an output
// only on others (once its window is complete). The read of the channel, with the payload copy after it, is
// predicated. With ac_fixed fields the write is predicated too and the body of the loop becomes a single basic block;
// with int fields (-DCOND_STRUCT_INT) the write stays in its conditional block, since the 64-bit subtraction feeding
// its payload is not moved into the predecessor.
//
// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_cond_struct.h"

void cond_struct(ac_channel<pixel_t>& in, ac_channel<result_t>& out)
{
   acc_t acc[2] = {0, 0};
   for(unsigned i = 0; i < COND_STRUCT_ITERATIONS; ++i)
   {
      pixel_t x;
      if(i >= 2 && i < COND_STRUCT_ITERATIONS - 2)
      {
         x = in.read();
      }
      else
      {
#pragma clang loop unroll(full)
         for(unsigned c = 0; c < 2; ++c)
         {
            x.data[c] = 0;
         }
      }
#pragma clang loop unroll(full)
      for(unsigned c = 0; c < 2; ++c)
      {
         acc[c] += x.data[c];
      }
      if((i & 3) == 3)
      {
         result_t r;
         r.data[0] = acc[0];
         r.data[1] = acc[1];
         r.data[2] = acc[0] - acc[1];
         r.data[3] = x.data[0];
         out.write(r);
      }
   }
}
