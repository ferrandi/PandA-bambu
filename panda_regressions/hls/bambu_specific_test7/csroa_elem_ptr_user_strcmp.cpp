// Two element pointers into the same partitioned object, both walked without a bound: the copy of my_strcmp
// receives the banks of loc twice, with two offsets, and none of them is noalias.
#define N 8
__attribute__((noinline)) static int my_strcmp(const char* a, const char* b)
{
   int n = 0;
   while(a[n] && a[n] == b[n])
      n++;
   return a[n] - b[n];
}
int top(const char data[N])
{
   char loc[N];
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 2 dim = 1
   for(int i = 0; i < N; i++)
      loc[i] = data[i];
   return my_strcmp(&loc[1], &loc[4]);
}
