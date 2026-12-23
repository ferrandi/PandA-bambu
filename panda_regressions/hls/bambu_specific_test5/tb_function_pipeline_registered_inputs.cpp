#include <iostream>

extern "C" int fp_top(int a, int b);

/* The co-simulation compares each result with the one of the C execution */
int main()
{
   for(int a : {1, -7, 123456})
      for(int b : {0, 5, -9})
         std::cout << "fp_top(" << a << ", " << b << ") = " << fp_top(a, b) << '\n';
   return 0;
}
