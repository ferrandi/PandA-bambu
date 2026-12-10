// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
//
// A moving sum over a stream, kept in a static record: a circular buffer of the last inputs, its head index and the
// running sum, { T data[N]; unsigned head; unsigned sum; }. Not an hls4ml kernel, the same shape as its line buffers.
// As one object the record is one memory: every iteration loads and stores the head, the oldest input and the sum
// in it, six accesses on two ports, and the head and the sum, two counters, stay in memory. Once the record is
// split into its fields, the head and the sum are carried in registers and the buffer is a memory with one load and
// one store per iteration. The testbench calls the function twice (64 is not a multiple of the depth): the head and
// the sum must keep their value from one call to the next. With the options of the list (nx2h540tsc, 20 ns) a call
// takes about 516 cycles as one memory (8 per iteration) and 389 once split (6 per iteration): the list entry caps the
// simulation at 450 cycles per call, so that losing the split fails the test.
#include "ac_channel_moving_average.h"

template <unsigned N>
struct moving_sum
{
   unsigned add(unsigned value)
   {
      const unsigned oldest = data[head];
      data[head] = value;
      head = head + 1 == N ? 0 : head + 1;
      sum = sum + value - oldest;
      return sum;
   }

 private:
   unsigned data[N];
   unsigned head = 0;
   unsigned sum = 0;
};

void moving_average(ac_channel<elem_t>& in, ac_channel<elem_t>& out)
{
   static moving_sum<MOVING_AVERAGE_DEPTH> window;
   for(unsigned i = 0; i < MOVING_AVERAGE_ITERATIONS; ++i)
   {
      const unsigned x = in.read().to_uint();
      out.write(elem_t(window.add(x) / MOVING_AVERAGE_DEPTH));
   }
}
