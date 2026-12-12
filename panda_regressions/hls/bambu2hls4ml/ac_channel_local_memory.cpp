// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
//
// Channel accesses next to internal memory that the channel calls do touch, or may: the orderings that must stay.
// - default: struct payloads, returned by the read through a local temporary (sret) and passed to the write, next to
//   a static buffer, in a pipelined loop;
// - LOCAL_MEMORY_NB_READ: the non-blocking read writes the payload and its valid flag in local objects, next to a
//   static buffer and counter updated only when it succeeds;
// - LOCAL_MEMORY_WAR: a load that may read the static object the next read overwrites, after a store to another
//   static (whose order with the read is dropped): the load must still precede the read.
#include "ac_channel_local_memory.h"

#if defined(LOCAL_MEMORY_NB_READ)
void local_memory(ac_channel<elem_t>& in, ac_channel<elem_t>& out)
{
   static unsigned buf[8];
   static unsigned cnt;
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      elem_t e;
      if(in.nb_read(e))
      {
         const unsigned x = e.to_uint();
         buf[cnt % 8] += x * (buf[(cnt + 3) % 8] + 1);
         cnt = cnt + 1 + (x & 1);
      }
      const unsigned y = buf[(cnt + 7) % 8] * 5 + buf[i % 8] + cnt;
      out.write(elem_t(y));
      buf[(i + 2) % 8] ^= y;
   }
}
#elif defined(LOCAL_MEMORY_WAR)
static pix_t v;
static int G[8];
static int* tab[2];

void local_memory(ac_channel<pix_t>& in, ac_channel<int>& out)
{
   tab[0] = &v.a;
   tab[1] = &G[3];
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      G[i & 7] = static_cast<int>(i);
      const int t = *tab[i & 1];
      v = in.read();
      out.write(t + v.b);
   }
}
#else
void local_memory(ac_channel<pack_t>& in, ac_channel<pack_t>& out)
{
   static unsigned buf[8];
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      const pack_t p = in.read();
      const unsigned y = buf[i % 8];
      buf[i % 8] = p.v[0] + p.v[3];
      pack_t q;
      q.v[0] = p.v[0] * p.v[1] * y * y * 7 + p.v[2];
      q.v[1] = p.v[1] * y * p.v[3] + 1;
      q.v[2] = p.v[2] ^ y;
      q.v[3] = p.v[3] * p.v[0] * p.v[0] * y;
      out.write(q);
   }
}
#endif
