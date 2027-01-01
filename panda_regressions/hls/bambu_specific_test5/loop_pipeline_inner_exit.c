/* The inner loop is one basic block, and its exit is the back edge of the outer loop: the exit test of the outer loop
   is in its header, which is too large to be copied by the loop rotation. The inner loop ends, so it is pipelined. */
__attribute__((noinline)) int lp_inner_exit(const int* a, const int* b)
{
   int s = 0;
   int i = 0;
   for(;;)
   {
      unsigned x = (unsigned)a[i];
      unsigned y = (unsigned)b[i];
      unsigned z = (x * 3 + y) ^ (x >> 3) ^ (y << 2);
      z = z * 5 + (x & y) - (x | 7) + (y % 13) + (x / 3) + (z >> 4) + (z << 1) + (x ^ 0x55) + (y ^ 0x33);
      if(x == 0)
      {
         return s + z;
      }
      i++;
      s += z & 1;
      do
      {
#ifdef LP_INNER_EXIT_PIPELINE
#pragma HLS pipeline II = 1
#endif
         s += b[x & 3] * (x & 7);
         x >>= 1;
      } while(x);
   }
}

int main(void)
{
   static const int a[6] = {5, 1000, 77, 3, 123456, 0};
   static const int b[6] = {9, 4, 7, 300, 11, 2};
   return lp_inner_exit(a, b) == 0;
}
