/* #pragma HLS pipeline in C, built as C99 and as gnu89 (--std=...). In C89 an if pushes no scope of its own, so after
 * 'for(...) if(c)' the for scope is still current and only the token before the '(' tells the two headers apart.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_sum.c. */
#define N 32

int lp_sum(const int in[N], int a, int n)
{
   int acc = 0;
   int i;
#if defined(LP_IF_IN_UNBRACED_FOR)
   /* body of an if that is the unbraced body of a for: not directly in the loop body */
   for(i = 0; i < n; ++i)
      if(a)
#pragma HLS pipeline II=2
         acc += in[i] * a + 3;
#elif defined(LP_IF_IN_UNBRACED_WHILE)
   i = 0;
   while(i++ < n)
      if(a)
#pragma HLS pipeline II=2
         acc += in[i - 1] * a + 3;
#else
   for(i = 0; i < n; ++i)
#pragma HLS pipeline II=2
      acc += in[i] * a + 3;
#endif
   return acc;
}
