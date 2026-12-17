#include <iostream>

#define N 32

extern "C" int lp_nested(const int in[N], int n, int m);
extern "C" int lp_nest_const(const int in[N], int n);
extern "C" int lp_two_loops(const int in[N], int n);

static int check(const char* name, int got, int expected)
{
   if(got != expected)
   {
      std::cerr << name << " = " << got << ", expected " << expected << '\n';
      return 1;
   }
   return 0;
}

int main()
{
   int in[N];
   for(int i = 0; i < N; ++i)
      in[i] = (i - 11) * 7;

   int errors = 0;

   {
      const int n = 4, m = 8;
      int gold = 0;
      for(int i = 0; i < n; ++i)
      {
         for(int j = 0; j < m; ++j)
            gold += in[i * m + j] ^ j;
         gold *= 3;
      }
      errors += check("lp_nested", lp_nested(in, n, m), gold);
   }

   for(int n : {1, 8})
   {
      int gold = 0;
      for(int i = 0; i < n; ++i)
         for(int j = 0; j < 4; ++j)
            gold += in[i * 4 + j] * (j + 1);
      errors += check("lp_nest_const", lp_nest_const(in, n), gold);
   }

   for(int n : {1, 17})
   {
      int s = 0, p = 1;
      for(int i = 0; i < n; ++i)
         s += in[i];
      for(int i = 0; i < n; ++i)
         p += (in[i] ^ s) * 3;
      errors += check("lp_two_loops", lp_two_loops(in, n), p);
   }

   return errors;
}
