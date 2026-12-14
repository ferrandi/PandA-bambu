// A pointer that selects one of two elements of a completely partitioned array: LLVM 19 makes each element of a
// global a constant byte offset from it, and the select chooses between the two. Element 0 is the array itself.
int g[8];
int h[8];
int top(int x, int y, int j, int k)
{
#pragma HLS array_partition variable = g complete
#pragma HLS array_partition variable = h complete
   int l[8];
#pragma HLS array_partition variable = l complete
   for(int a = 0; a < 8; a++)
   {
      g[a] = x + a;
      h[a] = x - a;
      l[a] = y + a;
   }
   int* p = (k & 1) ? &g[1] : &g[2];
   *p = y;
   int* q = (k & 2) ? &h[1] : &h[6];
   q[1] = y;
   int* r = (k & 4) ? &g[0] : &g[5];
   *r += x;
   int* s = (k & 8) ? &l[0] : &l[3];
   *s = j;
   return g[j & 7] + *q + h[(j + 3) & 7] + l[(j + k) & 7];
}
