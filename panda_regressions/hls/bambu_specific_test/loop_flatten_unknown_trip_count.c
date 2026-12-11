/**
 * Test: a loop nest whose inner trip count SCEV cannot compute.
 *
 * The bound of the inner loop is read through a pointer that the stores of the
 * nest may modify, so its backedge-taken count is not computable. LLVM 13
 * LoopFlatten computes the trip count of a candidate loop from that count
 * without checking it, and clang-13 crashes on this function when
 * -enable-loop-flatten is given (fixed in LLVM 14). bambu does not enable
 * LoopFlatten with I386_CLANG13.
 */
#include <stdlib.h>

void nest(int a[16][16], int* n) __attribute__((noinline));

void nest(int a[16][16], int* n)
{
   int i, j;
   for(i = 0; i < 16; i++)
      for(j = 0; j < *n; j++)
         a[i][j]++;
}

int main()
{
   int a[16][16];
   int n = 5;
   int i, j;
   for(i = 0; i < 16; i++)
      for(j = 0; j < 16; j++)
         a[i][j] = i * 16 + j;
   nest(a, &n);
   for(i = 0; i < 16; i++)
      for(j = 0; j < 16; j++)
         if(a[i][j] != i * 16 + j + (j < 5 ? 1 : 0))
         {
            return 1;
         }
   return 0;
}
