#define N 32

/* Negative case: in C++ the declaration injected by the pragma would become the whole unbraced body,
 * moving the user's statement out of the loop (or of the if). The front-end must reject it. */
extern "C" int lp_unbraced(const int in[N], int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
#pragma HLS loop_pipeline II=2
      acc += n;
   for(int i = 0; i < n; ++i)
   {
      if(in[i] > 0)
#pragma HLS loop_pipeline II=2
         acc -= in[i];
   }
   return acc;
}
