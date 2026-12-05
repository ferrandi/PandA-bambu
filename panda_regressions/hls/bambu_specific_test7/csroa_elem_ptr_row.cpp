// A pointer into a row of loc, partitioned cyclically on its first dimension only, selected at run
// time: the row lies whole in one bank, laid out as in loc, so the callee may walk it, also before
// the element it receives. &loc[k][1] keeps all the indices with opaque pointers too.
#define R 4
#define C 4
__attribute__((noinline)) static int rowsum(int x[R], const int* row)
{
#pragma HLS ARRAY_PARTITION variable = x complete dim = 1
   int s = x[0] - x[3];
   for(int i = -1; i < C - 1; i++)
      s += row[i] * (i + 2);
   return s;
}
int top(const int data[R * C])
{
   int x[R];
   int loc[R][C];
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 2 dim = 1
   for(int r = 0; r < R; r++)
   {
      x[r] = data[r] * 2;
      for(int c = 0; c < C; c++)
         loc[r][c] = data[r * C + c];
   }
   return rowsum(x, &loc[data[6] & (R - 1)][1]);
}
