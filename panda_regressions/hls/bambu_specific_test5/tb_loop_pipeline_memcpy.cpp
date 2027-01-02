#include <cstdio>

extern "C" int lp_cpy_same(int same, int i, int x);
extern "C" int lp_cpy_chain(int step, int i, int x);

int main()
{
   int sum = 0;
   for(int t = 0; t < 10; ++t)
   {
#if defined(LP_CPY_CHAIN)
      sum += lp_cpy_chain(t % 3 + 1, t * 7 % 25, t * 11 + 3);
#else
      sum += lp_cpy_same(t % 3 == 1, t * 7 % 25, t * 11 + 3);
#endif
   }
   printf("sum=%d\n", sum);
   return 0;
}
