#include <iostream>

extern "C" unsigned fp_top(unsigned a, unsigned b);

/* The co-simulation compares each result with the one of the C execution */
int main()
{
   for(unsigned i = 0; i < 9; ++i)
      std::cout << "fp_top(" << i << ", " << i + 2 << ") = " << fp_top(i, i + 2) << '\n';
   return 0;
}
