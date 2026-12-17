// A global partitioned on its second dimension: g[2][j] selects the bank at run time, and LLVM turns the switch over
// the banks into a constant table of the addresses of row 2 in each bank, which the memory initialization has to
// write as the address of the bank plus the offset of the row.
int g[4][4];
int top(int x, int y, int j, int k)
{
#pragma HLS array_partition variable = g complete dim = 2
   g[1][0] = x;
   g[2][j & 3] = y;
   int* row = g[3];
   row[k & 3] = x + y;
   return g[k & 3][j & 3] + g[1][0];
}
