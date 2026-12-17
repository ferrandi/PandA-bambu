// A pointer to one of two elements of a completely partitioned argument, chosen in two branches (a phi) or by a
// select: LLVM 19 makes each element a constant byte offset from the argument, and the accesses through the pointer
// are the only ones on a that tell its element type. pick is not inlined, so that its argument stays partitioned and
// the phi of its banks is not one of top-level ports.
__attribute__((noinline)) static void pick(int a[8], int b[8], int k, int x)
{
#pragma HLS array_partition variable = a complete
#pragma HLS array_partition variable = b complete
   int* p;
   if(k & 1)
   {
      p = &a[1];
      b[0] = x;
   }
   else
   {
      p = &a[4];
      b[5] = -x;
   }
   *p = x + 3;
   int* q = (k & 2) ? &b[2] : &b[7];
   *q += x;
}

int top(const int in[8], int k, int x)
{
   int a[8], b[8];
   for(int i = 0; i < 8; i++)
   {
      a[i] = in[i];
      b[i] = in[7 - i] + k;
   }
   pick(a, b, k, x);
   int s = 0;
   for(int i = 0; i < 8; i++)
   {
      s += a[i] * (i + 1) - b[i] * (i + 3);
   }
   return s;
}
