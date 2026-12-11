// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_local_memory.h"

#include <cstdio>

int main()
{
   int errors = 0;
#if defined(LOCAL_MEMORY_NB_READ)
   ac_channel<elem_t> in, out;
   unsigned values[LOCAL_MEMORY_ITERATIONS];
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      values[i] = (i * 37 + 11) % 251;
      in.write(elem_t(values[i]));
   }
   local_memory(in, out);
   unsigned buf[8] = {0, 0, 0, 0, 0, 0, 0, 0};
   unsigned cnt = 0;
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      const unsigned x = values[i];
      buf[cnt % 8] += x * (buf[(cnt + 3) % 8] + 1);
      cnt = cnt + 1 + (x & 1);
      const unsigned y = buf[(cnt + 7) % 8] * 5 + buf[i % 8] + cnt;
      const elem_t got = out.read();
      if(got != elem_t(y))
      {
         printf("output %u: got %u, expected %u\n", i, got.to_uint(), elem_t(y).to_uint());
         ++errors;
      }
      buf[(i + 2) % 8] ^= y;
   }
#elif defined(LOCAL_MEMORY_WAR)
   ac_channel<pix_t> in;
   ac_channel<int> out;
   for(int i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      pix_t p;
      p.a = 100 + i;
      p.b = 1000 * (i + 1);
      p.c = 7;
      in.write(p);
   }
   local_memory(in, out);
   int G[8] = {0, 0, 0, 0, 0, 0, 0, 0};
   int va = 0;
   for(int i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      G[i & 7] = i;
      const int t = (i & 1) ? G[3] : va;
      va = 100 + i;
      const int expected = t + 1000 * (i + 1);
      const int got = out.read();
      if(got != expected)
      {
         printf("output %d: got %d, expected %d\n", i, got, expected);
         ++errors;
      }
   }
#else
   ac_channel<pack_t> in, out;
   static pack_t values[LOCAL_MEMORY_ITERATIONS];
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      for(unsigned k = 0; k < 4; ++k)
      {
         values[i].v[k] = (i * 37 + k * 11 + 5) % 251;
      }
      in.write(values[i]);
   }
   local_memory(in, out);
   unsigned buf[8] = {0, 0, 0, 0, 0, 0, 0, 0};
   for(unsigned i = 0; i < LOCAL_MEMORY_ITERATIONS; ++i)
   {
      const pack_t p = values[i];
      const unsigned y = buf[i % 8];
      buf[i % 8] = p.v[0] + p.v[3];
      pack_t q;
      q.v[0] = p.v[0] * p.v[1] * y * y * 7 + p.v[2];
      q.v[1] = p.v[1] * y * p.v[3] + 1;
      q.v[2] = p.v[2] ^ y;
      q.v[3] = p.v[3] * p.v[0] * p.v[0] * y;
      const pack_t got = out.read();
      for(unsigned k = 0; k < 4; ++k)
      {
         if(got.v[k] != q.v[k])
         {
            printf("output %u.%u: got %u, expected %u\n", i, k, got.v[k], q.v[k]);
            ++errors;
         }
      }
   }
#endif
   printf("%d errors\n", errors);
   return errors != 0;
}
