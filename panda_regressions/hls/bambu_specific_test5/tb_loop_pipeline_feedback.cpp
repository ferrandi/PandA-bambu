#include <iostream>

static int mix(int t, int i)
{
   t = t * t + i;
   t = t * (t + 3) + 1;
   t = t * (t ^ 5) + i;
   t = t * (t + 7) + 2;
   return t;
}

extern "C" int lp_fb_register(int a, int n);
extern "C" int lp_fb_memory(int n, unsigned c, unsigned d);
extern "C" int lp_fb_forward(int n);
extern "C" int lp_fb_output(int n, unsigned c);
extern "C" int lp_fb_early(int n, int c);
extern "C" int lp_fb_offset(int n, int m);
extern "C" int lp_fb_call(int n, int c);

static int check(const char* name, int got, int expected)
{
   if(got != expected)
   {
      std::cerr << name << " = " << got << ", expected " << expected << '\n';
      return 1;
   }
   return 0;
}

int main()
{
   int errors = 0;
   for(int a : {5, -7})
   {
      const int n = 40;
      int prev = 1, acc = 0, x = a;
      for(int i = 0; i < n; ++i)
      {
         acc += prev ^ i;
         x = x + 3;
         prev = x * x * 7 + 3;
      }
      errors += check("lp_fb_register", lp_fb_register(a, n), acc);
   }
   /* c == d: every load reads the slot stored by the previous iteration; c != d: it does not */
   for(unsigned c : {1u, 3u})
   {
      const int n = 40;
      const unsigned d = 1;
      unsigned short buf[8] = {0};
      int s = 0;
      unsigned p = 0;
      for(int i = 0; i < n; ++i)
      {
         s += buf[p];
         buf[(p + c) & 7] = (unsigned short)(i * i * 7 + (i >> 2) + 3);
         p = (p + d) & 7;
      }
      errors += check("lp_fb_memory", lp_fb_memory(n, c, d), s + buf[5]);
   }
   {
      const int n = 40;
      int buf[10] = {0};
      int s = 0;
      unsigned p = 0;
      for(int i = 0; i < n; ++i)
      {
         s += buf[p];
         const unsigned q = p == 9 ? 0 : p + 1;
         buf[q] = i * i * 7 + 3;
         p = q;
      }
      errors += check("lp_fb_forward", lp_fb_forward(n), s + buf[5]);
   }
   /* c == 1: the late store of iteration i and the early store of iteration i+1 write the same slot; c == 0: both
    * stores of an iteration write the same slot; c == 3: neither */
   for(unsigned c : {1u, 0u, 3u})
   {
      const int n = 40;
      unsigned short buf[8] = {0};
      unsigned p = 0;
      for(int i = 0; i < n; ++i)
      {
         buf[p] = (unsigned short)(i + 1);
         buf[(p + c) & 7] = (unsigned short)(i * i * 7 + (i >> 2) + 3);
         p = (p + 1) & 7;
      }
      int s = 0;
      for(int k = 0; k < 8; ++k)
      {
         s += buf[k] * (k + 1);
      }
      errors += check("lp_fb_output", lp_fb_output(n, c), s);
   }
   for(int c : {3, 5, 7})
   {
      const int n = 40;
      int buf[16];
      for(int k = 0; k < 16; ++k)
      {
         buf[k] = (k * c) & 15;
      }
      int x = 0, s = 0;
      for(int i = 0; i < n; ++i)
      {
         s += buf[x & 15];
         x = buf[buf[i & 15] & 15] + i;
      }
      errors += check("lp_fb_early", lp_fb_early(n, c), s + x);
   }
   for(int m : {3, 5})
   {
      const int n = 40;
      int buf[16];
      for(int k = 0; k < 16; ++k)
      {
         buf[k] = (k * m) & 15;
      }
      int x = 1, s = 0;
      for(int i = 0; i < n; ++i)
      {
         s += (i * m) + (x | 1);
         x = buf[buf[i & 15]] + i;
      }
      errors += check("lp_fb_offset", lp_fb_offset(n, m), s + x);
   }
   for(int c : {3, 5})
   {
      const int n = 40;
      int buf[16];
      for(int k = 0; k < 16; ++k)
      {
         buf[k] = k * c;
      }
      int s = 0;
      for(int i = 0; i < n; ++i)
      {
         const int v = buf[(i + 15) & 15];
         buf[i & 15] = v + mix(i * 13 + c, i);
         s += mix(v, i);
      }
      errors += check("lp_fb_call", lp_fb_call(n, c), s);
   }
   return errors;
}
