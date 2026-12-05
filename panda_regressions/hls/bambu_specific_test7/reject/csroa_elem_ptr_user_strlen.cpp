// The strlen of csroa_elem_ptr_strlen.cpp written out: the callee is visible, but its loop runs
// until the terminator, so its reach through s cannot be bounded and a pointer into the odd bank
// of loc would miss loc[2]. CSROA has to stop rather than narrow the operand to one bank.
#define N 8
__attribute__((noinline)) static int my_strlen(const char* s)
{
   int n = 0;
   while(s[n])
      n++;
   return n;
}
int top(const char data[N])
{
   char loc[N];
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 2 dim = 1
   for(int i = 0; i < N; i++)
      loc[i] = data[i];
   return my_strlen(&loc[1]);
}
