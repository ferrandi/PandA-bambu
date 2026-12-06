#include <hls_stream.h>

// Two dataflow modules take constant weight arrays of different sizes through a parameter with the same name, as
// two hls4ml Dense layers do (4x7 and 7x2 16-bit weights: 448 and 224 bits). The arrays must be folded into the
// modules: a "weights" bundle shared by the two modules would need two different data widths.
// The folded parameters come first and last, so the kept ones move down by one, among them the partitioned
// array between the two layers: architecture.xml must follow the new positions. The second layer reads the
// array after the token written by the first one.

static const short w1[4 * 7] = {1, -2, 3,  -4, 5,  -6, 7,  -1, 2, -3, 4,  -5, 6,  -7,
                                2, 1,  -1, 3,  -2, 4,  -3, 1,  1, 2,  -2, 3,  -3, 4};
static const short b1[7] = {1, -1, 2, -2, 3, -3, 4};
static const short w2[7 * 2] = {3, -1, 2, 4, -2, 1, 5, -3, 1, 2, -4, 3, 2, -1};
static const short b2[2] = {-5, 7};
static int hidden[7];

template <int N_IN, int N_OUT>
void dense_kernel(const int data[N_IN], int res[N_OUT], const short weights[N_IN * N_OUT], const short biases[N_OUT])
{
#pragma HLS ARRAY_PARTITION variable = weights complete
#pragma HLS ARRAY_PARTITION variable = biases complete
#pragma clang loop unroll(full)
   for(int j = 0; j < N_OUT; ++j)
   {
      int acc = biases[j];
#pragma clang loop unroll(full)
      for(int i = 0; i < N_IN; ++i)
      {
         acc += data[i] * weights[i * N_OUT + j];
      }
      res[j] = acc;
   }
}

template <int N_IN, int N_OUT>
void dense_in(const short weights[N_IN * N_OUT], hls::stream<int>& data_stream, int res[N_OUT],
              hls::stream<int>& token, const short biases[N_OUT])
{
   int data[N_IN];
#pragma HLS ARRAY_PARTITION variable = data complete
#pragma HLS ARRAY_PARTITION variable = res complete
#pragma clang loop unroll(full)
   for(int i = 0; i < N_IN; ++i)
   {
      data[i] = data_stream.read();
   }
   dense_kernel<N_IN, N_OUT>(data, res, weights, biases);
   token.write(1);
}

template <int N_IN, int N_OUT>
void dense_out(const short weights[N_IN * N_OUT], hls::stream<int>& token, int data[N_IN],
               hls::stream<int>& res_stream, const short biases[N_OUT])
{
   int res[N_OUT];
#pragma HLS ARRAY_PARTITION variable = data complete
#pragma HLS ARRAY_PARTITION variable = res complete
   token.read();
   dense_kernel<N_IN, N_OUT>(data, res, weights, biases);
#pragma clang loop unroll(full)
   for(int j = 0; j < N_OUT; ++j)
   {
      res_stream.write(res[j]);
   }
}

void dataflow_const_weights_widths(hls::stream<int>& input, hls::stream<int>& output)
{
#pragma HLS interface port = input mode = axis
#pragma HLS interface port = output mode = axis
#pragma HLS DATAFLOW
   hls::stream<int> token;
   dense_in<4, 7>(w1, input, hidden, token, b1);
   dense_out<7, 2>(w2, token, hidden, output, b2);
}
