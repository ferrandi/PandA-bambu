#include <cstdio>
int top(const int in[8], int k, int x);
static int ref(const int in[8], int k, int x)
{
   int a[8], b[8];
   for(int i = 0; i < 8; i++)
   {
      a[i] = in[i];
      b[i] = in[7 - i] + k;
   }
   int* p;
   if(k & 1)
   {
      p = &a[1];
      b[0] = x;
   }
   else
   {
      p = &a[4];
      b[5] = -x;
   }
   *p = x + 3;
   int* q = (k & 2) ? &b[2] : &b[7];
   *q += x;
   int s = 0;
   for(int i = 0; i < 8; i++)
   {
      s += a[i] * (i + 1) - b[i] * (i + 3);
   }
   return s;
}
int main()
{
   int err = 0;
   for(int k = 0; k < 4; k++)
   {
      int in[8];
      for(int i = 0; i < 8; i++)
      {
         in[i] = i * 7 - k;
      }
      err += top(in, k, 11 * k - 5) != ref(in, k, 11 * k - 5);
   }
   printf("errors=%d\n", err);
   return err;
}
