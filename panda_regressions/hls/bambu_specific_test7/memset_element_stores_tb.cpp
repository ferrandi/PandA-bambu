#include <cstdio>
#include <cstring>
int top(int n, unsigned c, unsigned d);
static int ref(int n, unsigned c, unsigned d)
{
   unsigned short zero[16] = {0};
   short table[8] = {3, -1, 4, 1, -5, 9, 2, -6};
   float weights[8] = {0.5f, -1.25f, 2.f, 3.5f, -0.75f, 1.f, 4.25f, -2.5f};
   int ones[16];
   memset(ones, 0xff, sizeof ones);
   int s = 0;
   for(int i = 0; i < n; ++i)
   {
      s += zero[(i + d) & 15] + table[(i * 3 + c) & 7] + ones[(i + c) & 15];
      zero[(i + c) & 15] = (unsigned short)(i * 7 + 3);
      table[(i + d) & 7] = (short)(s >> 3);
      ones[(i * 5 + d) & 15] ^= i;
      weights[(i + d) & 7] = weights[(i * 3 + c) & 7];
   }
   int bits;
   memcpy(&bits, &weights[c & 7], sizeof bits);
   return s + zero[c & 15] + table[d & 7] + ones[d & 15] + (bits >> 8);
}
int main()
{
   int err = 0;
   for(int t = 0; t < 6; t++)
   {
      const int n = t * 7;
      const unsigned c = t * 5 + 1, d = t * 3;
      err += top(n, c, d) != ref(n, c, d);
   }
   printf("errors=%d\n", err);
   return err;
}
