// Loops that walk a completely partitioned array with a pointer: their exit test compares the pointer with the end
// of the array, past its last element, which no bank holds. With !=, with <, as a do-while testing the stepped
// pointer, and from a start inside the array.
#define N 8
int top(int x, int y, int j, int k)
{
   int a[N], b[N], c[N];
#pragma HLS array_partition variable = a complete
#pragma HLS array_partition variable = b complete
#pragma HLS array_partition variable = c complete
   int v = x;
   for(int* p = a; p != a + N; p++)
      *p = v++;
   for(int* p = b; p < b + N; p++)
      *p = v++ * y;
   int* q = c;
   do
   {
      *q = v;
      v += y;
   } while(++q != c + N);
   for(int* p = a + 1; p != a + N - 1; p++)
      *p += c[k & 7];
   return a[j & 7] + b[k & 7] - c[(j + k) & 7];
}
