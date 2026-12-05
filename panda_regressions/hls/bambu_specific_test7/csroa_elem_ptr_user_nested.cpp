// weighted has a partitioned parameter of its own (w) and walks s without a bound through my_strlen: its copy
// receives the banks of w and of loc, the offset of &loc[2], and passes my_strlen an element pointer that
// needs a copy of my_strlen in turn.
#define N 8
__attribute__((noinline)) static int my_strlen(const char* s)
{
   int n = 0;
   while(s[n])
      n++;
   return n;
}
__attribute__((noinline)) static int weighted(int w[N], const char* s)
{
#pragma HLS ARRAY_PARTITION variable = w cyclic factor = 2 dim = 1
   return w[0] - w[1] + s[0] + 100 * my_strlen(s + 1);
}
int top(const char data[N], const int wdata[N])
{
   int w[N];
   char loc[N];
#pragma HLS ARRAY_PARTITION variable = loc block factor = 2 dim = 1
   for(int i = 0; i < N; i++)
   {
      w[i] = wdata[i];
      loc[i] = data[i];
   }
   return weighted(w, &loc[2]);
}
