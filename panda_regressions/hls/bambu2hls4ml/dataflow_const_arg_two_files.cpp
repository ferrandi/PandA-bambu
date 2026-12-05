// The dataflow module stage is called with the same constant k here and in dataflow_const_arg_two_files_b.cpp.
// The two files are compiled one at a time and linked afterwards: while this file is compiled, the call in the
// other file is not visible, so k must stay in the signature of stage. Had k been removed here, the call of
// the other file would pass 7 in place of x after the link, and out2 would get 50 instead of 7 * (x + 2) + 1.
// (Plain pointers: in a multi-file build hls::stream is not recognized as a channel.)

void stage(int* out, int k, int x)
{
   *out = k * x + 1;
}

// In dataflow_const_arg_two_files_b.cpp: calls stage(out, 7, x + 2).
void finish(int* out, int x);

void dataflow_const_arg_two_files(int x, int* out1, int* out2)
{
#pragma HLS DATAFLOW
   stage(out1, 7, x);
   finish(out2, x);
}
