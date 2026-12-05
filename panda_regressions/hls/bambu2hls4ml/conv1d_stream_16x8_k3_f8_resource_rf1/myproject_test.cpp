#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "firmware/myproject.h"
#include "firmware/nnet_utils/nnet_helpers.h"

#ifdef  __BAMBU__
#include <mdpi/mdpi_user.h>
#endif
// hls-fpga-machine-learning insert bram

#define CHECKPOINT 5000

namespace nnet {
bool trace_enabled = true;
std::map<std::string, void *> *trace_outputs = NULL;
size_t trace_type_size = sizeof(double);
} // namespace nnet

int main(int argc, char **argv) {

    // load input data from text file
    // bambu's --file-input-data copies the files next to the testbench, without tb_data/
    std::ifstream fin("tb_input_features.dat");
    if (!fin.is_open())
        fin.open("tb_data/tb_input_features.dat");
    // load predictions from text file
    std::ifstream fpr("tb_output_predictions.dat");
    if (!fpr.is_open())
        fpr.open("tb_data/tb_output_predictions.dat");

#ifdef RTL_SIM
    std::string RESULTS_LOG = "tb_data/rtl_cosim_results.log";
#else
    std::string RESULTS_LOG = "tb_data/csim_results.log";
#endif
    std::ofstream fout(RESULTS_LOG);

    std::string iline;
    std::string pline;
    int e = 0;

    if (fin.is_open() && fpr.is_open()) {
        while (std::getline(fin, iline) && std::getline(fpr, pline)) {
            if (e % CHECKPOINT == 0)
                std::cout << "Processing input " << e << std::endl;
            char *cstr = const_cast<char *>(iline.c_str());
            char *current;
            std::vector<float> in;
            current = strtok(cstr, " ");
            while (current != NULL) {
                in.push_back(atof(current));
                current = strtok(NULL, " ");
            }
            cstr = const_cast<char *>(pline.c_str());
            std::vector<float> pr;
            current = strtok(cstr, " ");
            while (current != NULL) {
                pr.push_back(atof(current));
                current = strtok(NULL, " ");
            }

            // hls-fpga-machine-learning insert data
      hls::stream<input_t> conv1d_input("conv1d_input");
      nnet::copy_data<float, input_t, 0, 16*8>(in, conv1d_input);
      hls::stream<result_t> layer2_out("layer2_out");

            // hls-fpga-machine-learning insert top-level-function
#ifdef  __BAMBU__
            m_param_alloc(0, sizeof(conv1d_input));
            m_param_alloc(1, sizeof(layer2_out));
#endif
            myproject(conv1d_input,layer2_out);

            if (e % CHECKPOINT == 0) {
                std::cout << "Predictions" << std::endl;
                // hls-fpga-machine-learning insert predictions
                for(int i = 0; i < 16*8; i++) {
                  std::cout << pr[i] << " ";
                }
                std::cout << std::endl;
                std::cout << "Quantized predictions" << std::endl;
                // hls-fpga-machine-learning insert quantized
                nnet::print_result<result_t, 16*8>(layer2_out, std::cout, true);
            }
            e++;

            // hls-fpga-machine-learning insert tb-output
            nnet::print_result<result_t, 16*8>(layer2_out, fout);
        }
        fin.close();
        fpr.close();
    } else {
        // all-zero inputs would hide any wrong result: the data files are required
        std::cout << "ERROR: Unable to open input/predictions file." << std::endl;
        return 1;
    }

    fout.close();
    std::cout << "INFO: Saved inference results to file: " << RESULTS_LOG << std::endl;

    return 0;
}
