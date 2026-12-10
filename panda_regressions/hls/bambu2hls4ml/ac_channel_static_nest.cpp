// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
//
// A stream processed as rows and columns, as an image kernel walks its pixels, keeping a running total in a static.
// Carried in a register across the inner loop only, the total is stored back at the end of every row: a store between
// the two loops that keeps LLVM from flattening the nest, so every row pays the fill and drain of the pipeline. Carried
// across the whole nest, it is stored once after it and the nest becomes one loop. The testbench calls the function
// twice: the total must keep its value from one call to the next. With the options of the list (nx2h540tsc, 20 ns) a
// call takes 99 cycles with the store at the end of every row and 70 with the nest flattened: the list entry caps the
// simulation at 85 cycles per call.
#include "ac_channel_static_nest.h"

void static_nest(ac_channel<elem_t>& in, ac_channel<elem_t>& out)
{
   static unsigned total = 0;
   for(unsigned r = 0; r < STATIC_NEST_ROWS; ++r)
   {
      for(unsigned c = 0; c < STATIC_NEST_COLS; ++c)
      {
         const unsigned x = in.read().to_uint();
         total = total + x;
         out.write(elem_t(x * x * 3 + total));
      }
   }
}
