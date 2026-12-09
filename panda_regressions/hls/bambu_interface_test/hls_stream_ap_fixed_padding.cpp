// ap_fixed<36,16> uses 5 bytes out of 8, the cosim compares the stream elements byte by byte
// so the 3 padding bytes must not make it fail
#include "ap_fixed.h"
#include "hls_stream.h"

typedef ap_fixed<16, 6> in_t;
typedef ap_fixed<36, 16> out_t;

void stream_ap_fixed_padding(hls::stream<in_t>& in, hls::stream<out_t>& out)
{
   for(int i = 0; i < 4; ++i)
      out.write(out_t(in.read()));
}
