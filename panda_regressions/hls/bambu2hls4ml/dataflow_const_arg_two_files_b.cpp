// Second file of dataflow_const_arg_two_files: it calls stage with the same constant as the first one.
void stage(int* out, int k, int x);

void finish(int* out, int x)
{
   stage(out, 7, x + 2);
}
