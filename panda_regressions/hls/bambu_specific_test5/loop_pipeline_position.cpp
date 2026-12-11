/* Where #pragma HLS pipeline may be written: function scope (function pipelining) or directly in a loop body (loop
 * pipelining). Any other position inside a function is rejected, even inside a loop.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

extern "C" int lp_sum(const int in[N], int a, int n)
{
   int acc = 0;
#if defined(LP_OUTSIDE)
   /* if block at function level: neither the function body nor a loop body */
   if(n > 0)
   {
#pragma HLS pipeline II=2
      acc = 0;
   }
#endif
#if defined(LP_FN_AFTER_SEMI)
   /* The ';' ends the unbraced loop body: the pragma after it is at function scope, not in the loop. */
   for(int i = 0; i < n; ++i)
      acc += in[i] * a + 3;
#pragma HLS pipeline
#else
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_IF_BLOCK)
      if(n > 0)
      {
#pragma HLS pipeline II=2
         acc += in[i] * a + 3;
      }
#elif defined(LP_IF_UNBRACED)
      if(n > 0)
#pragma HLS pipeline II=2
         acc += in[i] * a + 3;
#elif defined(LP_ELSE_UNBRACED)
      if(n <= 0)
         acc = 0;
      else
#pragma HLS pipeline II=2
         acc += in[i] * a + 3;
#elif defined(LP_PLAIN_BLOCK)
      {
#pragma HLS pipeline II=2
         acc += in[i] * a + 3;
      }
#elif defined(LP_SWITCH_CASE)
      switch(n > 0)
      {
         case 1:
#pragma HLS pipeline II=2
            acc += in[i] * a + 3;
            break;
         default:
            break;
      }
#else
      acc += in[i] * a + 3;
#endif
   }
#if defined(LP_FN_AFTER_BRACE)
   /* The '}' closes the loop body: the pragma after it is at function scope, not in the loop. */
#pragma HLS pipeline
#endif
#endif
   return acc;
}
