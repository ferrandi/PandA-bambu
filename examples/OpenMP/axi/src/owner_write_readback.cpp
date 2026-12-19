// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#pragma HLS interface port = a mode = bus
#pragma HLS interface port = b mode = bus
#pragma HLS interface port = c mode = bus
#pragma HLS bus mode = m_axi
int __attribute__((noinline)) owner_write_readback(const int* a, int* b, int* c, int n)
{
   // Each fork must finish its writes before the next master reads them.
   int i;
#pragma omp parallel num_threads(4)
   {
#pragma omp for private(i)
      for(i = 0; i < n; ++i)
      {
         b[i] = 3 * a[i] + 1;
      }
   }
#pragma omp parallel num_threads(4)
   {
#pragma omp for private(i)
      for(i = 0; i < n; ++i)
      {
         c[i] = b[i] + i;
      }
   }
   int sum = 0;
   for(i = 0; i < n; ++i)
   {
      sum += c[i];
   }
   return sum;
}
