#include <cstdio>
int top(int x, int y, int j, int k);
static int ref(int x, int y, int j, int k)
{
   int g[8], h[8];
   for(int a = 0; a < 8; a++)
   {
      g[a] = x + a;
      h[a] = x - a;
   }
   int* p = (k & 1) ? &g[1] : &g[2];
   *p = y;
   int* q = (k & 2) ? &h[1] : &h[6];
   q[1] = y;
   return g[j & 7] + *q + h[(j + 3) & 7];
}
int main()
{
   int err = 0;
   for(int t = 0; t < 8; t++)
   {
      const int x = t * 9 - 11, y = 5 - 2 * t, j = t * 3, k = t;
      err += top(x, y, j, k) != ref(x, y, j, k);
   }
   printf("errors=%d\n", err);
   return err;
}
