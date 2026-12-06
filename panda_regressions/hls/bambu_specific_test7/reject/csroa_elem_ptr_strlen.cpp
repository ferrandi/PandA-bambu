// strlen(&loc[1]) walks loc[1], loc[2], ... until the terminator, but loc is cyclic by two:
// a pointer into the odd bank would read loc[1], loc[3], ... and miss the terminator in loc[2].
// A function whose body CSROA cannot see has an unknown reach, so CSROA has to stop.
#include <string.h>
#define N 8
int top(const char data[N])
{
   char loc[N];
#pragma HLS ARRAY_PARTITION variable = loc cyclic factor = 2 dim = 1
   for(int i = 0; i < N; i++)
      loc[i] = data[i];
   return (int)strlen(&loc[1]);
}
