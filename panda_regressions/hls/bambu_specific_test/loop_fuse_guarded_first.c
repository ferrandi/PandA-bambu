/**
 * Test: two adjacent loops with the same trip count, where only the first one
 * runs under a condition.
 *
 * Before LLVM 16, LoopFuse rejects a guarded loop that follows an unguarded
 * one, but not the opposite: it fuses the guarded first loop with the
 * unguarded second one and crashes. The IR dump plugin runs LoopFuse only with
 * LLVM 16 and later.
 */
#include <stdlib.h>

int rescale(short s[160], int scalauto) __attribute__((noinline));

int rescale(short s[160], int scalauto)
{
   short* p = s;
   int k;
   int sum = 0;
   if(scalauto > 0)
      for(k = 159; k >= 0; k--)
         *p++ <<= scalauto;
   for(k = 0; k < 160; k++)
      sum += s[k];
   return sum;
}

int main()
{
   short s[160];
   int k;
   int expected = 0;
   for(k = 0; k < 160; k++)
   {
      s[k] = (short)(k - 80);
      expected += (k - 80) * 4;
   }
   if(rescale(s, 2) != expected)
   {
      return 1;
   }
   if(rescale(s, 0) != expected)
   {
      return 1;
   }
   return 0;
}
