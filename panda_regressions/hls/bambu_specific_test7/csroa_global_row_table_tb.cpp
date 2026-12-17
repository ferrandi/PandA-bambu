#include <cstdio>
int top(int x, int y, int j, int k);
static int r[4][4];
static int ref(int x, int y, int j, int k)
{
   r[1][0] = x;
   r[2][j & 3] = y;
   int* row = r[3];
   row[k & 3] = x + y;
   return r[k & 3][j & 3] + r[1][0];
}
int main()
{
   int err = 0;
   for(int t = 0; t < 12; t++)
   {
      const int x = t * 4 - 13, y = 7 - t, j = t * 3 + 1, k = t * 5;
      err += top(x, y, j, k) != ref(x, y, j, k);
   }
   printf("errors=%d\n", err);
   return err;
}
