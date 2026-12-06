#include <cstdio>
void top(const int data[16], int out[16]);
int main()
{
   int d[16], o[16];
   for(int i = 0; i < 16; i++)
      d[i] = i * 7 - 20;
   top(d, o);
   int err = 0;
   for(int i = 0; i < 16; i++)
      err += o[i] != d[i] * 2 + 1 + i;
   printf("errors=%d\n", err);
   return err;
}
