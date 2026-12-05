#include <cstdio>
void top(const int data[16], int out[16], int other[16]);
int main()
{
   int d[16], o[16], x[16];
   for(int i = 0; i < 16; i++)
      d[i] = 11 - i * 3;
   top(d, o, x);
   int err = 0;
   for(int i = 0; i < 16; i++)
      err += (o[i] != d[i] * 2 + i) + (x[i] != d[i] + 1);
   printf("errors=%d\n", err);
   return err;
}
