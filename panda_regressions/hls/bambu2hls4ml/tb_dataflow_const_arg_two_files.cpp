extern void dataflow_const_arg_two_files(int x, int* out1, int* out2);

int main()
{
   const int x = 35;
   int out1 = 0;
   int out2 = 0;
   dataflow_const_arg_two_files(x, &out1, &out2);
   // stage(out, 7, v) writes 7 * v + 1: 246 and 260. With the signature of stage changed in the first file only,
   // the call of the second file reads 7 for v after the link, and out2 gets 50. The co-simulation also compares
   // out1 and out2 with the values of this host run.
   return (out1 != 7 * x + 1) + (out2 != 7 * (x + 2) + 1);
}
