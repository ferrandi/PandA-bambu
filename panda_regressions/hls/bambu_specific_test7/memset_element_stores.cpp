// Local arrays filled by a memset (zero initialization and a constant byte) and by a memcpy (constant initializers of
// integers and of floating point values): the expansion of these intrinsics writes whole elements, so that each array
// is always accessed with one data size and is implemented as a memory of that size. check_sds_arrays.py checks the
// memories of the generated design.
int top(int n, unsigned c, unsigned d)
{
   unsigned short zero[16] = {0};
   short table[8] = {3, -1, 4, 1, -5, 9, 2, -6};
   float weights[8] = {0.5f, -1.25f, 2.f, 3.5f, -0.75f, 1.f, 4.25f, -2.5f};
   int ones[16];
   __builtin_memset(ones, 0xff, sizeof ones);
   int s = 0;
   for(int i = 0; i < n; ++i)
   {
      s += zero[(i + d) & 15] + table[(i * 3 + c) & 7] + ones[(i + c) & 15];
      zero[(i + c) & 15] = (unsigned short)(i * 7 + 3);
      table[(i + d) & 7] = (short)(s >> 3);
      ones[(i * 5 + d) & 15] ^= i;
      weights[(i + d) & 7] = weights[(i * 3 + c) & 7];
   }
   int bits;
   __builtin_memcpy(&bits, &weights[c & 7], sizeof bits);
   return s + zero[c & 15] + table[d & 7] + ones[d & 15] + (bits >> 8);
}
