#include <iostream>

extern "C" int hold_top(const int in[8], int a, unsigned b, long long d);

/* The co-simulation compares each result with the one of the C execution */
int main()
{
   const int in[8] = {-77, 3, 1000, -5, 42, -1, 0, 65537};
   for(int a : {5, -3, 0, 123456})
   {
      for(unsigned b : {0U, 7U, 0x80000001U})
      {
         std::cout << hold_top(in, a, b, (static_cast<long long>(a) << 33) - static_cast<long long>(b)) << '\n';
      }
   }
   return 0;
}
