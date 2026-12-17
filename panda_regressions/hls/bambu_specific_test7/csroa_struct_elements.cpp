// Arrays of structs, which LLVM 19 reaches through byte offsets: a partitioned parameter read only at constant
// indices, whose accesses load an int field and not the element (the element type comes from the array passed by
// the caller), and a partitioned local read at run-time indices, whose field offset is chained on the element.
struct S
{
   int re;
   int im;
};
__attribute__((noinline)) static int f(S a[8], int k)
{
#pragma HLS array_partition variable = a complete
   return a[1].im - a[0].im + a[3].re * k;
}
int top(int x, int y, int k)
{
   S s[8];
#pragma HLS array_partition variable = s complete
   for(int i = 0; i < 8; i++)
   {
      s[i].re = x + i;
      s[i].im = y + 7 * i * i;
   }
   return f(s, k) + s[k & 7].re - s[(k + 3) & 7].im;
}
