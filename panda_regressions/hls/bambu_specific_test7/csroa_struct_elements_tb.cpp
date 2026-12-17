#include <cstdio>
struct S
{
   int re;
   int im;
};
int top(int x, int y, int k);
static int ref(int x, int y, int k)
{
   S s[8];
   for(int i = 0; i < 8; i++)
   {
      s[i].re = x + i;
      s[i].im = y + 7 * i * i;
   }
   return s[1].im - s[0].im + s[3].re * k + s[k & 7].re - s[(k + 3) & 7].im;
}
int main()
{
   int err = 0;
   for(int t = 0; t < 8; t++)
   {
      const int x = 100 * (t + 1), y = 1000 * (t + 2), k = t * 3 + 1;
      err += top(x, y, k) != ref(x, y, k);
   }
   printf("errors=%d\n", err);
   return err;
}
