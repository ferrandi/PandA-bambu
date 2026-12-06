// An element pointer into a two dimensional object, walked across its rows: p[n] is element 6 + n of loc,
// that is loc[(6 + n) / 4][(6 + n) % 4], in bank (6 + n) % 2 of the cyclic partition of the second dimension.
#define R 4
#define C 4
__attribute__((noinline)) static int count_until_zero(const int* p)
{
   int n = 0;
   while(p[n])
      n++;
   return n;
}
int top(const int data[R * C])
{
   int loc[R][C];
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 2 dim = 2
   for(int r = 0; r < R; r++)
      for(int c = 0; c < C; c++)
         loc[r][c] = data[r * C + c];
   return count_until_zero(&loc[1][2]);
}
