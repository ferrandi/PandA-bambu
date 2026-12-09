// Feeds an 8x8x2 image to sepconv2d_function_pipeline and compares every output pixel with a direct computation of
// the separable convolution on the same fixed-point types (no rounding happens in the accumulations, so the results
// must be identical).
//
// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "sepconv2d_function_pipeline.h"

#include <cstdio>

#ifndef SEPCONV_PAD
#define SEPCONV_PAD 0
#endif

static const double dw_w[18] = {0.0147873759,  -0.1800180674, 0.3195221126, -0.3708993495, -0.0990608335,
                                -0.2953697443, -0.0008766651, 0.4588953555, 0.0511553586,  -0.0589656830,
                                0.2648853958,  0.0738743246,  0.0086331367, -0.0260769725, -0.3350597024,
                                0.1362054646,  -0.0140065849, 0.4396994412};
static const double pw_w[8] = {-0.3544371128, -0.6069531441, -0.4399743080, 0.3667466640,
                               0.3220510483,  -0.3180935383, -0.3451895714, -0.0892529488};
static const double pw_b[4] = {0.2757816911, -0.7242486477, 0.7238371968, 0.8338875175};

int main()
{
   const int size = SEPCONV_SIZE;
   const int in = SEPCONV_SIZE + 2 * SEPCONV_PAD;
   const int out = in - 2;
   input_t::value_type image[SEPCONV_SIZE + 2 * SEPCONV_PAD][SEPCONV_SIZE + 2 * SEPCONV_PAD][2];
   hls::stream<input_t> input_1;
   hls::stream<result_t> layer5_out;
   for(int y = 0; y < in; ++y)
   {
      for(int x = 0; x < in; ++x)
      {
         for(int c = 0; c < 2; ++c)
         {
            image[y][x][c] = 0;
         }
      }
   }
   for(int y = 0; y < size; ++y)
   {
      for(int x = 0; x < size; ++x)
      {
         input_t pixel;
         for(int c = 0; c < 2; ++c)
         {
            pixel[c] = ((y * 13 + x * 7 + c * 5) % 23 - 11) / 8.0;
            image[y + SEPCONV_PAD][x + SEPCONV_PAD][c] = pixel[c];
         }
         input_1.write(pixel);
      }
   }

   sepconv2d_function_pipeline(input_1, layer5_out);

   int errors = 0;
   int outputs = 0;
   for(int y = 0; y < out; ++y)
   {
      for(int x = 0; x < out; ++x)
      {
         if(layer5_out.empty())
         {
            printf("missing output pixel (%d, %d)\n", y, x);
            return 1;
         }
         const result_t got = layer5_out.read();
         ++outputs;
         sepconv_depthwise_result_t::value_type dw[2];
         for(int c = 0; c < 2; ++c)
         {
            sepconv_depthwise_accum_t acc = 0;
            for(int ky = 0; ky < 3; ++ky)
            {
               for(int kx = 0; kx < 3; ++kx)
               {
                  acc += image[y + ky][x + kx][c] * sepconv_depthwise_weight_t(dw_w[(ky * 3 + kx) * 2 + c]);
               }
            }
            dw[c] = acc;
         }
         for(int f = 0; f < 4; ++f)
         {
            sepconv_pointwise_accum_t acc = sepconv_pointwise_bias_t(pw_b[f]);
            for(int c = 0; c < 2; ++c)
            {
               acc += dw[c] * sepconv_pointwise_weight_t(pw_w[c * 4 + f]);
            }
            const result_t::value_type expected = acc;
            if(got[f] != expected)
            {
               printf("pixel (%d, %d) filter %d: got %f, expected %f\n", y, x, f, got[f].to_double(),
                      expected.to_double());
               ++errors;
            }
         }
      }
   }
   if(!layer5_out.empty())
   {
      printf("too many output pixels\n");
      ++errors;
   }
   printf("%d output pixels, %d errors\n", outputs, errors);
   return errors != 0;
}
