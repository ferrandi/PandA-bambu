#include <iostream>

#define N 32

extern "C" int lp_sum(const int in[N], int a, int n);

int main()
{
   int in[N];
   for(int i = 0; i < N; ++i)
      in[i] = (i - 11) * 7;

   int errors = 0;
   for(int n : {0, 1, 5, N})
   {
      int gold = 0;
      for(int i = 0; i < n; ++i)
         gold += in[i] * 5 + 3;
      const int got = lp_sum(in, 5, n);
      if(got != gold)
      {
         std::cerr << "lp_sum(n=" << n << ") = " << got << ", expected " << gold << '\n';
         ++errors;
      }
   }
   return errors;
}
