#include "ap_fixed.h"
#include "hls_stream.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

typedef ap_fixed<16, 6> in_t;
typedef ap_fixed<36, 16> out_t;

void stream_ap_fixed_padding(hls::stream<in_t>& in, hls::stream<out_t>& out);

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

   hls::stream<out_t> out;
   stream_ap_fixed_padding(in, out);
   while(!out.empty())
      printf("%f\n", out.read().to_double());
   return 0;
}
