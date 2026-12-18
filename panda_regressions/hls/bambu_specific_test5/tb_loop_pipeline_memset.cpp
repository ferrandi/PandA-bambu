#include <cstdio>
#include <cstring>

extern "C" int lp_mem_function(int x, unsigned c);
extern "C" int lp_mem_loop(int n, unsigned c);
struct lp_mem_record
{
   int a;
   short b;
   char c[6];
};
extern "C" int lp_mem_struct(int x, struct lp_mem_record* out);

int main()
{
   int sum = 0;
   for(int t = 0; t < 8; ++t)
   {
#if defined(LP_MEM_FUNCTION)
      sum += lp_mem_function(t * 37 - 5, t * 3 + 1);
#elif defined(LP_MEM_LOOP)
      sum += lp_mem_loop(t * 3, t * 5 + 2);
#else
      struct lp_mem_record r;
      std::memset(&r, 0x55, sizeof r);
      sum += lp_mem_struct(t * 29 - 7, &r);
      sum += r.a + r.b + r.c[0] + r.c[1] + r.c[2] + r.c[3] + r.c[4] + r.c[5];
#endif
   }
   printf("sum=%d\n", sum);
   return 0;
}
