#include <initializer_list>
#include <iostream>

#define N 32

#if defined(LP_CALLEE_STORE)
extern "C" int lp_sum(const int in[N], int a, int n, int out[N]);
#else
extern "C" int lp_sum(const int in[N], int a, int n);
#endif

/* The co-simulation compares each result with the one of the C execution */
int main()
{
   int in[N];
   for(int i = 0; i < N; ++i)
      in[i] = (i - 11) * 7;
   for(int n : {0, 1, 5, 9, N})
      for(int a : {5, -3})
      {
#if defined(LP_CALLEE_STORE)
         int out[N] = {};
         const int res = lp_sum(in, a, n, out);
#else
         const int res = lp_sum(in, a, n);
#endif
         std::cout << "lp_sum(n=" << n << ", a=" << a << ") = " << res << '\n';
      }
   return 0;
}
