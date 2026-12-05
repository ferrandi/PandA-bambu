#include <cstdio>
void top(const int data[32], int out[32]);
int main()
{
   int d[32], o[32];
   for(int i = 0; i < 32; i++)
      d[i] = i * 5 - 9;
   top(d, o);
   int err = 0;
   for(int i = 0; i < 32; i++)
      err += o[i] != d[i] * 3 + 1 + i;
   printf("errors=%d\n", err);
   return err;
}
