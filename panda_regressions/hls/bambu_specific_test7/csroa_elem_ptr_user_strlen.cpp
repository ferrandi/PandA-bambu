// The strlen of csroa_elem_ptr_strlen.cpp written out: the loop of my_strlen runs until the terminator, so
// its reach through s cannot be bounded and no single bank of loc holds what it may read. CSROA then gives
// the callee every bank of loc plus the offset of &loc[1]: s[n] is loc[1 + n], in bank (1 + n) % 2.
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
