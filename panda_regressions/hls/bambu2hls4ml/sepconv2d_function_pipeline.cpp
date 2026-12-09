// Separable 2D convolution, io_stream, latency strategy: an 8x8x2 input, a 3x3 depthwise kernel and a 1x1 pointwise
// kernel with 4 filters. SEPCONV_PAD=1 pads the input with one row/column of zeros (same padding), SEPCONV_PAD=0 does
// not (valid padding).
//
// The layer is reduced from the hls4ml nnet_utils sources (nnet_sepconv2d_fused_stream.h, nnet_conv_stream.h,
// nnet_depthwise_product.h, nnet_dense_latency.h, nnet_mult.h) of hls4ml
// (https://github.com/fastmachinelearning/hls4ml), Copyright the hls4ml authors, licensed under the Apache License,
// Version 2.0 (see LICENSES/Apache-2.0.txt). Changes: the layer configuration is inlined, the weights are constants,
// and the function-level pipeline pragma of depthwise_product_latency is enabled with II=1 instead of
// II=CONFIG_T::reuse_factor.
//
// What this test pins down: depthwise_product_latency is pipelined as a whole, and its Accum1/Accum2 loops have no
// unroll pragma of their own. The pipeline pragma alone must have them fully unrolled.
//
// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "ap_fixed.h"
#include "ap_int.h"
#include "ap_shift_reg.h"
#include "hls_stream.h"

#ifndef SEPCONV_PAD
#define SEPCONV_PAD 0
#endif

#include "sepconv2d_function_pipeline.h"

namespace nnet
{
   template <class data_T, class res_T, typename CONFIG_T>
   res_T cast(typename CONFIG_T::accum_t x)
   {
      return (res_T)x;
   }

   template <class data_T, class res_T, typename CONFIG_T>
   void depthwise_product_latency(data_T data[CONFIG_T::n_in], res_T res[CONFIG_T::n_out],
                                  const typename CONFIG_T::weight_t weights[CONFIG_T::n_in * CONFIG_T::n_out],
                                  const typename CONFIG_T::bias_t biases[CONFIG_T::n_out])
   {
      typename CONFIG_T::accum_t mult[CONFIG_T::n_in];
      typename CONFIG_T::accum_t acc[CONFIG_T::n_out];

#pragma HLS PIPELINE II = 1

#pragma HLS ARRAY_PARTITION variable = mult complete

   // Do the matrix-multiply
   Product:
#pragma clang loop unroll(full)
      for(int ii = 0; ii < CONFIG_T::n_in; ii++)
      {
         mult[ii] = data[ii] * weights[ii];
      }

   // Initialize accumulator with input biases
   ResetAccum:
#pragma clang loop unroll(full)
      for(int iacc = 0; iacc < CONFIG_T::n_out; iacc++)
      {
         acc[iacc] = (typename CONFIG_T::accum_t)biases[iacc];
      }

   // Accumulate multiplication result: no unroll pragma here
   Accum1:
      for(int ii = 0; ii < CONFIG_T::n_in / CONFIG_T::n_out; ii++)
      {
      Accum2:
         for(int jj = 0; jj < CONFIG_T::n_out; jj++)
         {
            int index = ii * CONFIG_T::n_out + jj;
            acc[jj] += mult[index];
         }
      }

   // Cast to "res_t" type
   Result:
#pragma clang loop unroll(full)
      for(int ires = 0; ires < CONFIG_T::n_out; ires++)
      {
         res[ires] = cast<data_T, res_T, CONFIG_T>(acc[ires]);
      }
   }

   template <class data_T, class res_T, typename CONFIG_T>
   void dense_latency(data_T data[CONFIG_T::n_in], res_T res[CONFIG_T::n_out],
                      const typename CONFIG_T::weight_t weights[CONFIG_T::n_in * CONFIG_T::n_out],
                      const typename CONFIG_T::bias_t biases[CONFIG_T::n_out])
   {
      typename CONFIG_T::accum_t mult[CONFIG_T::n_in * CONFIG_T::n_out];
      typename CONFIG_T::accum_t acc[CONFIG_T::n_out];
#pragma HLS ARRAY_PARTITION variable = mult complete
#pragma HLS ARRAY_PARTITION variable = acc complete

   Product1:
#pragma clang loop unroll(full)
      for(int ii = 0; ii < CONFIG_T::n_in; ii++)
      {
      Product2:
#pragma clang loop unroll(full)
         for(int jj = 0; jj < CONFIG_T::n_out; jj++)
         {
            int index = ii * CONFIG_T::n_out + jj;
            mult[index] = data[ii] * weights[index];
         }
      }

   ResetAccum:
#pragma clang loop unroll(full)
      for(int iacc = 0; iacc < CONFIG_T::n_out; iacc++)
      {
         acc[iacc] = (typename CONFIG_T::accum_t)biases[iacc];
      }

   Accum1:
#pragma clang loop unroll(full)
      for(int ii = 0; ii < CONFIG_T::n_in; ii++)
      {
      Accum2:
#pragma clang loop unroll(full)
         for(int jj = 0; jj < CONFIG_T::n_out; jj++)
         {
            int index = ii * CONFIG_T::n_out + jj;
            acc[jj] += mult[index];
         }
      }

   Result:
#pragma clang loop unroll(full)
      for(int ires = 0; ires < CONFIG_T::n_out; ires++)
      {
         res[ires] = cast<data_T, res_T, CONFIG_T>(acc[ires]);
      }
   }

   template <class data_T, typename CONFIG_T>
   void kernel_shift_2d(
       typename data_T::value_type shift_buffer[CONFIG_T::filt_height][CONFIG_T::n_chan],
       typename data_T::value_type kernel_window[CONFIG_T::filt_width * CONFIG_T::filt_height * CONFIG_T::n_chan])
   {
#pragma HLS inline
      // Shift kernel_window by one step to the left
      static const int filt_width = CONFIG_T::filt_width - 1;
   KernelShiftWidth:
#pragma clang loop unroll(full)
      for(int i_iw = 0; i_iw < filt_width; i_iw++)
      {
      KernelShiftHeight:
#pragma clang loop unroll(full)
         for(unsigned i_ih = 0; i_ih < CONFIG_T::filt_height; i_ih++)
         {
         KernelShiftChannel:
#pragma clang loop unroll(full)
            for(unsigned i_ic = 0; i_ic < CONFIG_T::n_chan; i_ic++)
            {
               kernel_window[i_ih * CONFIG_T::filt_width * CONFIG_T::n_chan + i_iw * CONFIG_T::n_chan + i_ic] =
                   kernel_window[i_ih * CONFIG_T::filt_width * CONFIG_T::n_chan + (i_iw + 1) * CONFIG_T::n_chan + i_ic];
            }
         }
      }

      // Insert shift_buffer column into right-most column of kernel
      static const int lastheight = (CONFIG_T::filt_width - 1) * CONFIG_T::n_chan;
   KernelPushHeight:
#pragma clang loop unroll(full)
      for(int i_ih = 0; i_ih < CONFIG_T::filt_height; i_ih++)
      {
      KernelPushChannel:
#pragma clang loop unroll(full)
         for(int i_ic = 0; i_ic < CONFIG_T::n_chan; i_ic++)
         {
            kernel_window[lastheight + i_ih * CONFIG_T::filt_width * CONFIG_T::n_chan + i_ic] =
                shift_buffer[i_ih][i_ic];
         }
      }
   }

   template <class data_T, typename CONFIG_T>
   void shift_line_buffer(
       const data_T& in_elem,
       ap_shift_reg<typename data_T::value_type, CONFIG_T::in_width> line_buffer[CONFIG_T::filt_height - 1]
                                                                                [CONFIG_T::n_chan],
       typename data_T::value_type kernel_window[CONFIG_T::filt_height * CONFIG_T::filt_width * CONFIG_T::n_chan])
   {
      // Temporary buffer for popped (shifted) elements
      typename data_T::value_type shift_buffer[CONFIG_T::filt_height][CONFIG_T::n_chan];
#pragma HLS ARRAY_PARTITION variable = shift_buffer complete dim = 0

   UpdateBuffer:
#pragma clang loop unroll(full)
      for(int i_ic = 0; i_ic < CONFIG_T::n_chan; i_ic++)
      {
         // Insert pixel(s) at end of shift buffer
         shift_buffer[CONFIG_T::filt_height - 1][i_ic] = in_elem[i_ic];
      }

   LineBufferDataIn:
#pragma clang loop unroll(full)
      for(int i_ic = 0; i_ic < CONFIG_T::n_chan; i_ic++)
      {
      // Shift the shift buffer into the line buffer
      LineBufferShift:
#pragma clang loop unroll(full)
         for(unsigned i_ih = 1; i_ih < CONFIG_T::filt_height; i_ih++)
         {
            typename data_T::value_type pop_elem =
                line_buffer[i_ih - 1][i_ic].shift(shift_buffer[CONFIG_T::filt_height - i_ih][i_ic]);
            shift_buffer[CONFIG_T::filt_height - i_ih - 1][i_ic] = pop_elem;
         }
      }
      kernel_shift_2d<data_T, CONFIG_T>(shift_buffer, kernel_window);
   }

   template <class data_T, class dw_res_T, typename CONFIG_T>
   bool depthwise_compute_buffer_2d_local(const data_T& in_elem,
                                          ap_shift_reg<typename data_T::value_type, CONFIG_T::in_width>
                                              line_buffer[CONFIG_T::filt_height - 1][CONFIG_T::n_chan],
                                          dw_res_T& dw_pack, const typename CONFIG_T::weight_t* weights,
                                          const typename CONFIG_T::bias_t* biases)
   {
#pragma HLS inline
      const static int lShiftX = CONFIG_T::filt_width - 1;
      const static int lShiftY = CONFIG_T::filt_height - 1;

      static int pX = 0;
      static int pY = 0;
      static int sX = 0;
      static int sY = 0;

      static typename data_T::value_type kernel_data[CONFIG_T::filt_height * CONFIG_T::filt_width * CONFIG_T::n_chan];
#pragma HLS ARRAY_PARTITION variable = kernel_data complete

      typename dw_res_T::value_type res_out[CONFIG_T::n_chan];
#pragma HLS ARRAY_PARTITION variable = res_out complete dim = 0

      shift_line_buffer<data_T, CONFIG_T>(in_elem, line_buffer, kernel_data);

      const bool output_ready = (sX - lShiftX) == 0 && (sY - lShiftY) == 0 && pY > lShiftY - 1 && pX > lShiftX - 1;
      if(output_ready)
      {
         depthwise_product_latency<typename data_T::value_type, typename dw_res_T::value_type,
                                   typename CONFIG_T::mult_config>(kernel_data, res_out, weights, biases);
      CastDepthwiseResult:
#pragma clang loop unroll(full)
         for(unsigned channel = 0; channel < CONFIG_T::n_filt; channel++)
         {
            dw_pack[channel] = res_out[channel];
         }
      }

      if(pX + 1 == CONFIG_T::in_width)
      {
         pX = 0;
         sX = 0;
         if(pY + 1 == CONFIG_T::in_height)
         {
            pY = 0;
            sY = 0;
         }
         else
         {
            pY = pY + 1;
            sY = ((sY - lShiftY) == 0) ? sY - CONFIG_T::stride_height + 1 : sY + 1;
         }
      }
      else
      {
         pX = pX + 1;
         sX = ((sX - lShiftX) == 0) ? sX - CONFIG_T::stride_width + 1 : sX + 1;
      }

      return output_ready;
   }

   template <class dw_res_T, class res_T, typename CONFIG_T>
   void pointwise_compute_local(const dw_res_T& dw_pack, res_T& res_pack, const typename CONFIG_T::weight_t* weights,
                                const typename CONFIG_T::bias_t* biases)
   {
#pragma HLS inline
      typename dw_res_T::value_type data[CONFIG_T::n_chan];
#pragma HLS ARRAY_PARTITION variable = data complete

      typename res_T::value_type res[CONFIG_T::n_filt];
#pragma HLS ARRAY_PARTITION variable = res complete

   CopyPointwiseInput:
#pragma clang loop unroll(full)
      for(unsigned channel = 0; channel < CONFIG_T::n_chan; channel++)
      {
         data[channel] = dw_pack[channel];
      }

      dense_latency<typename dw_res_T::value_type, typename res_T::value_type, typename CONFIG_T::mult_config>(
          data, res, weights, biases);

   CastPointwiseResult:
#pragma clang loop unroll(full)
      for(unsigned filter = 0; filter < CONFIG_T::n_filt; filter++)
      {
         res_pack[filter] = res[filter];
      }
   }

   template <class data_T, class dw_res_T, class res_T, typename CONFIG_T>
   void separable_conv_2d_local_cl(hls::stream<data_T>& data, hls::stream<res_T>& res,
                                   const typename CONFIG_T::depthwise_config::weight_t* depthwise_weights,
                                   const typename CONFIG_T::pointwise_config::weight_t* pointwise_weights,
                                   const typename CONFIG_T::depthwise_config::bias_t* depthwise_biases,
                                   const typename CONFIG_T::pointwise_config::bias_t* pointwise_biases)
   {
      static ap_shift_reg<typename data_T::value_type, CONFIG_T::depthwise_config::in_width>
          line_buffer[CONFIG_T::depthwise_config::filt_height - 1][CONFIG_T::depthwise_config::n_chan];
#pragma HLS ARRAY_PARTITION variable = line_buffer complete dim = 0

   PaddedHeight:
      for(unsigned padded_y = 0; padded_y < CONFIG_T::depthwise_config::in_height; padded_y++)
      {
      PaddedWidth:
         for(unsigned padded_x = 0; padded_x < CONFIG_T::depthwise_config::in_width; padded_x++)
         {
            data_T input_pack;
            const bool source_pixel =
                padded_y >= CONFIG_T::pad_top && padded_y < CONFIG_T::pad_top + CONFIG_T::source_height &&
                padded_x >= CONFIG_T::pad_left && padded_x < CONFIG_T::pad_left + CONFIG_T::source_width;
            if(source_pixel)
            {
               input_pack = data.read();
            }
            else
            {
            ZeroPaddingPack:
#pragma clang loop unroll(full)
               for(unsigned channel = 0; channel < data_T::size; channel++)
               {
                  input_pack[channel] = 0;
               }
            }

            dw_res_T dw_pack;
            const bool output_ready =
                depthwise_compute_buffer_2d_local<data_T, dw_res_T, typename CONFIG_T::depthwise_config>(
                    input_pack, line_buffer, dw_pack, depthwise_weights, depthwise_biases);
            if(output_ready)
            {
               res_T res_pack;
               pointwise_compute_local<dw_res_T, res_T, typename CONFIG_T::pointwise_config>(
                   dw_pack, res_pack, pointwise_weights, pointwise_biases);
               res.write(res_pack);
            }
         }
      }
   }
} // namespace nnet

struct config4_mult
{
   static const unsigned n_in = 18;
   static const unsigned n_out = 2;
   typedef sepconv_depthwise_accum_t accum_t;
   typedef bias4_t bias_t;
   typedef sepconv_depthwise_weight_t weight_t;
};

struct config4
{
   static const unsigned in_height = SEPCONV_SIZE + 2 * SEPCONV_PAD;
   static const unsigned in_width = SEPCONV_SIZE + 2 * SEPCONV_PAD;
   static const unsigned n_chan = 2;
   static const unsigned filt_height = 3;
   static const unsigned filt_width = 3;
   static const unsigned n_filt = 2;
   static const unsigned stride_height = 1;
   static const unsigned stride_width = 1;
   typedef sepconv_depthwise_weight_t weight_t;
   typedef bias4_t bias_t;
   typedef config4_mult mult_config;
};

struct config6_mult
{
   static const unsigned n_in = 2;
   static const unsigned n_out = 4;
   typedef sepconv_pointwise_accum_t accum_t;
   typedef sepconv_pointwise_bias_t bias_t;
   typedef sepconv_pointwise_weight_t weight_t;
};

struct config6
{
   static const unsigned n_chan = 2;
   static const unsigned n_filt = 4;
   typedef sepconv_pointwise_weight_t weight_t;
   typedef sepconv_pointwise_bias_t bias_t;
   typedef config6_mult mult_config;
};

struct config7
{
   typedef config4 depthwise_config;
   typedef config6 pointwise_config;
   static const unsigned source_height = SEPCONV_SIZE;
   static const unsigned source_width = SEPCONV_SIZE;
   static const unsigned pad_top = SEPCONV_PAD;
   static const unsigned pad_left = SEPCONV_PAD;
};

static const sepconv_depthwise_weight_t w4[18] = {
    0.0147873759,  -0.1800180674, 0.3195221126,  -0.3708993495, -0.0990608335, -0.2953697443,
    -0.0008766651, 0.4588953555,  0.0511553586,  -0.0589656830, 0.2648853958,  0.0738743246,
    0.0086331367,  -0.0260769725, -0.3350597024, 0.1362054646,  -0.0140065849, 0.4396994412};
static const bias4_t b4[2] = {0, 0};
static const sepconv_pointwise_weight_t w5[8] = {-0.3544371128, -0.6069531441, -0.4399743080, 0.3667466640,
                                                 0.3220510483,  -0.3180935383, -0.3451895714, -0.0892529488};
static const sepconv_pointwise_bias_t b5[4] = {0.2757816911, -0.7242486477, 0.7238371968, 0.8338875175};

void sepconv2d_function_pipeline(hls::stream<input_t>& input_1, hls::stream<result_t>& layer5_out)
{
#pragma HLS interface mode = axis port = input_1
#pragma HLS interface mode = axis port = layer5_out
   nnet::separable_conv_2d_local_cl<input_t, sepconv_depthwise_result_t, result_t, config7>(input_1, layer5_out, w4, w5,
                                                                                            b4, b5);
}
