// csroa_elem_ptr_user_strlen.cpp with a block partition: &loc[2] is in the first block, and the string may
// run into the second one (loc[4..7]), so my_strlen receives both banks and the offset 2.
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
#pragma HLS ARRAY_PARTITION variable = loc block factor = 2 dim = 1
   for(int i = 0; i < N; i++)
      loc[i] = data[i];
   return my_strlen(&loc[2]);
}
