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
extern "C" int lp_mem_struct(int x);
extern "C" int lp_mem_struct_pointer(int x, struct lp_mem_record* out);
extern "C" int lp_mem_interface(struct lp_mem_record out[4], int i, int x);
extern "C" int lp_mem_move(int x, unsigned c);
extern "C" int lp_mem_disabled(int n, unsigned c);
extern "C" int lp_mem_long(int x, unsigned c);
extern "C" int lp_mem_table(int n, unsigned c);

int main()
{
   int sum = 0;
   for(int t = 0; t < 8; ++t)
   {
#if defined(LP_MEM_FUNCTION)
      sum += lp_mem_function(t * 37 - 5, t * 3 + 1);
#elif defined(LP_MEM_LOOP)
      sum += lp_mem_loop(t * 3, t * 5 + 2);
#elif defined(LP_MEM_INTERFACE)
      struct lp_mem_record r[4];
      std::memset(r, 0x55, sizeof r);
      sum += lp_mem_interface(r, t * 3 + 1, t * 29 - 7);
      for(int k = 0; k < 4; ++k)
      {
         sum += r[k].a + r[k].b + r[k].c[0] + r[k].c[1] + r[k].c[2] + r[k].c[3] + r[k].c[4] + r[k].c[5];
      }
#elif defined(LP_MEM_DISABLED)
      sum += lp_mem_disabled(t * 3, t * 7 + 1);
#elif defined(LP_MEM_LONG)
      sum += lp_mem_long(t * 37 - 5, t * 3 + 1);
#elif defined(LP_MEM_TABLE)
      sum += lp_mem_table(t, t * 7 + 1);
#elif defined(LP_MEM_MOVE)
      sum += lp_mem_move(t * 37 - 5, t * 3 + 1);
#elif defined(LP_MEM_STRUCT_POINTER)
      struct lp_mem_record r;
      std::memset(&r, 0x55, sizeof r);
      sum += lp_mem_struct_pointer(t * 29 - 7, &r);
      sum += r.a + r.b + r.c[0] + r.c[1] + r.c[2] + r.c[3] + r.c[4] + r.c[5];
#else
      sum += lp_mem_struct(t * 29 - 7);
#endif
   }
   printf("sum=%d\n", sum);
   return 0;
}
