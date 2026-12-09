// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ac_channel_static_buffer.h"

#include <cstdio>

int main()
{
   ac_channel<elem_t> in;
   ac_channel<elem_t> out;
   elem_t values[STATIC_BUFFER_ITERATIONS];
   for(unsigned i = 0; i < STATIC_BUFFER_ITERATIONS; ++i)
   {
      values[i] = elem_t((i * 37 + 11) % 251);
      in.write(values[i]);
   }
#ifdef POINTER_BUFFER
   elem_t buf[STATIC_BUFFER_SIZE] = {0, 0, 0, 0, 0, 0, 0, 0};
   static_buffer(in, out, buf);
#else
   static_buffer(in, out);
#endif

   elem_t ref[STATIC_BUFFER_SIZE] = {0, 0, 0, 0, 0, 0, 0, 0};
   int errors = 0;
   for(unsigned i = 0; i < STATIC_BUFFER_ITERATIONS; ++i)
   {
      const unsigned x = values[i].to_uint();
      const unsigned y = ref[i % STATIC_BUFFER_SIZE].to_uint();
      ref[i % STATIC_BUFFER_SIZE] = values[i];
      const unsigned z = x * x * x * y * y * 7 + x * 3 + y;
      const elem_t got = out.read();
      if(got != elem_t(z))
      {
         printf("output %u: got %u, expected %u\n", i, got.to_uint(), elem_t(z).to_uint());
         ++errors;
      }
   }
#ifdef POINTER_BUFFER
   for(unsigned k = 0; k < STATIC_BUFFER_SIZE; ++k)
   {
      if(buf[k] != ref[k])
      {
         printf("buf[%u]: got %u, expected %u\n", k, buf[k].to_uint(), ref[k].to_uint());
         ++errors;
      }
   }
#endif
   printf("%d errors\n", errors);
   return errors != 0;
}
