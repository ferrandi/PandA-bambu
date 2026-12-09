#ifndef HLS_STREAM_AP_FIXED_STRUCT_PADDING_H
#define HLS_STREAM_AP_FIXED_STRUCT_PADDING_H

#include "ap_fixed.h"
#include "hls_stream.h"

typedef ap_fixed<16, 6> in_t;

struct result_t
{
   ap_fixed<36, 16> data[4];
};

void stream_ap_fixed_struct_padding(hls::stream<in_t>& in, hls::stream<result_t>& out);

#endif
