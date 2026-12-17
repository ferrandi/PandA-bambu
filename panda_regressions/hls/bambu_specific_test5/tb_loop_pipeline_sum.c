/* C89 version of tb_loop_pipeline_sum.cpp, for the C tops */
#include <stdio.h>

#define N 32

int lp_sum(const int in[N], int a, int n);

int main(void)
{
   static const int sizes[] = {0, 1, 5, N};
   int in[N];
   int errors = 0;
   int i, k;
   for(i = 0; i < N; ++i)
      in[i] = (i - 11) * 7;

   for(k = 0; k < 4; ++k)
   {
      const int n = sizes[k];
      int gold = 0;
      int got;
      for(i = 0; i < n; ++i)
         gold += in[i] * 5 + 3;
      got = lp_sum(in, 5, n);
      if(got != gold)
      {
         fprintf(stderr, "lp_sum(n=%d) = %d, expected %d\n", n, got, gold);
         ++errors;
      }
   }
   return errors;
}
