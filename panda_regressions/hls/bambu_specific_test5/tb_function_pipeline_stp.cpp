#include <iostream>

#define LEN 16

/* The co-simulation compares each result, and the memory written by the design, with those of the C execution */
#if defined(FP_STP_CHANNEL)
#include "ac_channel.h"

void fp_top(ac_channel<int>& in, ac_channel<int>& out, int k);

int main()
{
   ac_channel<int> in;
   ac_channel<int> out;
   for(int i = 0; i < 6; ++i)
   {
      const int v = i * 13 - 40;
      const int k = i + 1;
      in.write(v);
      fp_top(in, out, k);
      const int got = out.read();
      if(got != v * k * v)
      {
         std::cerr << "fp_top(" << v << ", k=" << k << ") = " << got << ", expected " << v * k * v << '\n';
         return 1;
      }
   }
   return 0;
}
#else
extern "C" int fp_top(int data[LEN], int a);

int main()
{
   for(int a = 1; a < 6; ++a)
   {
      int data[LEN];
      for(int i = 0; i < LEN; ++i)
      {
         data[i] = i * 13 - 40;
      }
      std::cout << "fp_top(a=" << a << ") = " << fp_top(data, a) << '\n';
   }
   return 0;
}
#endif
