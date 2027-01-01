#include <string.h>

struct R
{
   int a;
   int b;
   int c[2];
};

int top_struct(struct R* out, int i, int x);

int main()
{
   struct R out[4];
   int i, sum = 0;
   memset(out, 0x5a, sizeof(out));
   for(i = 0; i < 4; ++i)
   {
      sum += top_struct(out, i, i + 1);
   }
   for(i = 0; i < 4; ++i)
   {
      if(out[i].a != 0 || out[i].b != i + 1 || out[i].c[0] != 0 || out[i].c[1] != i + 2)
      {
         return 1;
      }
   }
   return sum != 10;
}
