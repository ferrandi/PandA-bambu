#include <cstdio>

extern "C" int lp_cpy_unrolled(int n, int x);

int main()
{
   for(int t = 0; t < 8; ++t)
   {
      const int x = t * 11 + 5;
      // the third element of every row is the one of the first row
      const int n = 4 * t + 1;
      const int expected = (x + 2) * 3 + n + (n ^ x) + x + 2;
      if(lp_cpy_unrolled(n, x) != expected)
      {
         printf("wrong result for n=%d x=%d\n", n, x);
         return 1;
      }
   }
   return 0;
}
