// A pointer that selects one of two elements of a completely partitioned global: LLVM 19 makes each element a
// constant byte offset from the global, and the select chooses between the two.
int g[8];
int h[8];
int top(int x, int y, int j, int k)
{
#pragma HLS array_partition variable = g complete
#pragma HLS array_partition variable = h complete
   for(int a = 0; a < 8; a++)
   {
      g[a] = x + a;
      h[a] = x - a;
   }
   int* p = (k & 1) ? &g[1] : &g[2];
   *p = y;
   int* q = (k & 2) ? &h[1] : &h[6];
   q[1] = y;
   return g[j & 7] + *q + h[(j + 3) & 7];
}
