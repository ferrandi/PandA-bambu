#include <iostream>

#include "myproject.h"
#include "parameters.h"


void myproject(
    input_t input_1[4*4*1],
    result_t layer2_out[3*3*1]
) {

    // hls-fpga-machine-learning insert IO
    #pragma HLS ARRAY_PARTITION variable=input_1 complete dim=0
    #pragma HLS ARRAY_PARTITION variable=layer2_out complete dim=0
    #pragma HLS DATAFLOW

    // hls-fpga-machine-learning insert load weights
#ifndef __BAMBU__
    static bool loaded_weights = false;
    if (!loaded_weights) {
        nnet::load_weights_from_txt<model_default_t, 4>(w2, "w2.txt");
        nnet::load_weights_from_txt<model_default_t, 1>(b2, "b2.txt");
        loaded_weights = true;    }
#endif
    // ****************************************
    // NETWORK INSTANTIATION
    // ****************************************

    // hls-fpga-machine-learning insert layers

    nnet::conv_2d_cl<input_t, result_t, config2>(input_1, layer2_out, w2, b2); // conv2d

}

