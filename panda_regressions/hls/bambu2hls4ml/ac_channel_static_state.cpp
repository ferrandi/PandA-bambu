// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
//
// A stream loop that keeps its position in static counters, as the line buffers of hls4ml do: col is advanced on
// every iteration, row only when col wraps, odd only on odd inputs. Each counter is loaded at the start of an
// iteration and stored in one branch only, a memory recurrence that held the loop at II=3 (about 196 cycles per call).
// The counters are carried in registers across the loop and written back when it exits: II=2, about 132 cycles. They
// keep their value from one call to the next: the testbench calls the function twice, and 64 is not a multiple of the
// row width. The list entry caps the simulation at 165 cycles per call, so that losing the promotion fails the test.
#include "ac_channel_static_state.h"

void static_state(ac_channel<elem_t>& in, ac_channel<elem_t>& out)
{
   static unsigned col = 0;
   static unsigned row = 0;
   static unsigned odd = 0;
   for(unsigned i = 0; i < STATIC_STATE_ITERATIONS; ++i)
   {
      const unsigned x = in.read().to_uint();
      const unsigned z = x * x * (col + 1) + row * 3 + odd;
      out.write(elem_t(z));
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
