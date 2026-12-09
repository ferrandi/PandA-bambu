// same as hls_stream_ap_fixed_padding with a struct of ap_fixed, like the hls4ml io_stream types
#include "hls_stream_ap_fixed_struct_padding.h"

void stream_ap_fixed_struct_padding(hls::stream<in_t>& in, hls::stream<result_t>& out)
{
   for(int i = 0; i < 4; ++i)
   {
      const in_t x = in.read();
      result_t y;

      for(int j = 0; j < 4; ++j)
         y.data[j] = x;
      out.write(y);
   }
}
