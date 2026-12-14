#include <cstdio>
#define N 8
int top(int x, int y, int j, int k);
static int ref(int x, int y, int j, int k)
{
   int a[N], b[N], c[N];
   int v = x;
   for(int i = 0; i < N; i++)
      a[i] = v++;
   for(int i = 0; i < N; i++)
      b[i] = v++ * y;
   for(int i = 0; i < N; i++)
   {
      c[i] = v;
      v += y;
   }
   for(int i = 1; i < N - 1; i++)
      a[i] += c[k & 7];
   return a[j & 7] + b[k & 7] - c[(j + k) & 7];
}
int main()
{
   int err = 0;
   for(int t = 0; t < 8; t++)
   {
      const int x = t * 7 - 20, y = 3 - t, j = t * 3 + 1, k = t * 5 + 2;
      err += top(x, y, j, k) != ref(x, y, j, k);
   }
   printf("errors=%d\n", err);
   return err;
}
