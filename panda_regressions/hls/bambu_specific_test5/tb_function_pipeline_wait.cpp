#include <iostream>

#define LEN 16

extern "C" int fp_top(const int in[LEN], int k);

/* The co-simulation compares each result with that of the C execution. The operands make the waits long, short and
 * empty: a wait can end before or after the units that run beside it. */
int main()
{
   static const int data[][LEN] = {{-40, -27, -14, -1, 12, 25, 38, 51, 64, 77, 90, 103, 116, 129, 142, 155},
                                   {7, 1, 2, 0, 1, 3, 1, 0, 2, 5, 1, 1, 0, 9, 1, 2},
                                   {1000003, 0, -77777, 1, 2, 65535, -3, 5, 0, 0, 1, 31, -31, 4, 8, 100}};
   int k = 2;
   for(const auto& in : data)
   {
      std::cout << "fp_top(k=" << k << ") = " << fp_top(in, k) << '\n';
      k += 3;
   }
   return 0;
}
