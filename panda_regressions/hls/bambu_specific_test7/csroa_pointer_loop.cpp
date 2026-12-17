// Loops that walk a completely partitioned array with a pointer: their exit test compares the pointer with the end
// of the array, past its last element, which no bank holds. With !=, with <, as a do-while testing the stepped
// pointer, from a start inside the array, down from the end, up to a bound known at run time, and with two pointers
// walking from the two ends.
#define N 8
int top(int x, int y, int j, int k)
{
   int a[N], b[N], c[N], d[N];
#pragma HLS array_partition variable = a complete
#pragma HLS array_partition variable = b complete
#pragma HLS array_partition variable = c complete
#pragma HLS array_partition variable = d complete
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
   for(int* p = d + N; p != d;)
      *--p = v++;
   const int n = (k & 3) + 4;
   for(int* p = d; p != d + n; p++)
      *p += j;
   for(int *p = b, *r = b + N - 1; p < r; p++, r--)
   {
      const int t = *p;
      *p = *r;
      *r = t;
   }
   return a[j & 7] + b[k & 7] - c[(j + k) & 7] + d[(j + 3) & 7];
}
