// The element passed to my_strlen is selected at run time (&loc[start]) in one call and at compile time
// (&loc[1]) in the other: both calls go to the same copy of my_strlen, which receives the four banks of loc
// and the offset of the element as a parameter.
#define N 8
__attribute__((noinline)) static int my_strlen(const char* s)
{
   int n = 0;
   while(s[n])
      n++;
   return n;
}
int top(const char data[N], unsigned start)
{
   char loc[N];
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 4 dim = 1
   for(int i = 0; i < N; i++)
      loc[i] = data[i];
   return my_strlen(&loc[start & 3]) + 10 * my_strlen(&loc[1]);
}
