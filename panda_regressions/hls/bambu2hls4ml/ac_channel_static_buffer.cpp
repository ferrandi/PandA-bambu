// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
//
// A stream loop that keeps a window of its last inputs in a buffer. With an internal static buffer the channel
// accesses are not ordered with the buffer accesses (the channels cannot touch it), so the loop is pipelined: II=2,
// set by the store-to-load recurrence of the buffer, about 130 cycles instead of about 260 (the list entry caps the
// simulation at 200 cycles). With POINTER_BUFFER the buffer is reached through a pointer parameter, another external
// interface: its accesses keep their order with the channel accesses and the loop is not pipelined.
#include "ac_channel_static_buffer.h"

#ifdef POINTER_BUFFER
void static_buffer(ac_channel<elem_t>& in, ac_channel<elem_t>& out, elem_t buf[STATIC_BUFFER_SIZE])
{
#else
void static_buffer(ac_channel<elem_t>& in, ac_channel<elem_t>& out)
{
   static elem_t buf[STATIC_BUFFER_SIZE];
#endif
   for(unsigned i = 0; i < STATIC_BUFFER_ITERATIONS; ++i)
   {
      const unsigned x = in.read().to_uint();
      const unsigned y = buf[i % STATIC_BUFFER_SIZE].to_uint();
      buf[i % STATIC_BUFFER_SIZE] = x;
      const unsigned z = x * x * x * y * y * 7 + x * 3 + y;
      out.write(elem_t(z));
   }
}
