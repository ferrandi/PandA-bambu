#include <iostream>

#define N 32

extern "C" int lp_nested(const int in[N], int n, int m);
extern "C" int lp_nest_const(const int in[N], int n);
extern "C" int lp_perfect_nest(const int in[N]);
extern "C" int lp_split_counter(const int in[N], int n);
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

   {
      int gold = 0;
      for(int i = 0; i < 4; ++i)
         for(int j = 0; j < 8; ++j)
            gold += in[i * 8 + j] * (j + 3);
      errors += check("lp_perfect_nest", lp_perfect_nest(in), gold);
   }

   {
      /* lp_split_counter keeps its counters across calls: call it once */
      const int n = 17;
      int gold = 0, x = 0, y = 0;
      for(int i = 0; i < n; ++i)
      {
         if(x > 1 && y > 1)
            gold += in[i];
         if(x + 1 == 4)
         {
            x = 0;
            y = y + 1 == 4 ? 0 : y + 1;
         }
         else
            x = x + 1;
      }
      errors += check("lp_split_counter", lp_split_counter(in, n), gold);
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
