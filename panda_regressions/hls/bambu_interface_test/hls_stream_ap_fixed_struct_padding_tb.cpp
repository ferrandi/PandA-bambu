#include "hls_stream_ap_fixed_struct_padding.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

static unsigned char fill_byte = 0x11;

// the memory is filled with different bytes every time in order to
// test that padding bytes do not make differences (ac_types puts them to zero on copy)
void* operator new(std::size_t n)
{
   void* p = malloc(n);

   if(!p)
      throw std::bad_alloc();
   memset(p, fill_byte++, n);
   return p;
}

void operator delete(void* p) noexcept
{
   free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
   free(p);
}

int main()
{
   hls::stream<in_t> in;
   for(int i = 0; i < 4; ++i)
      in.write(in_t(i));

   hls::stream<result_t> out;
   stream_ap_fixed_struct_padding(in, out);
   while(!out.empty())
   {
      const result_t y = out.read();
      printf("%f %f %f %f\n", y.data[0].to_double(), y.data[1].to_double(), y.data[2].to_double(),
             y.data[3].to_double());
   }
   return 0;
}
