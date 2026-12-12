/* #pragma HLS pipeline on unbraced loop bodies: the pragma applies to the loop and the next statement stays its body.
 * The variant is selected with --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_sum.cpp. */
#define N 32

/* Range over in[0, n) for the range-based for */
struct lp_range
{
   const int* b;
   const int* e;
   const int* begin() const
   {
      return b;
   }
   const int* end() const
   {
      return e;
   }
};

extern "C" int lp_sum(const int in[N], int a, int n)
{
   int acc = 0;
#if defined(LP_FOR)
   for(int i = 0; i < n; ++i)
#pragma HLS pipeline II=2
      acc += in[i] * a + 3;
#elif defined(LP_WHILE)
   int i = 0;
   while(i < n)
#pragma HLS pipeline II=2
      acc += in[i++] * a + 3;
#elif defined(LP_DO)
   if(n > 0)
   {
      int i = 0;
      do
#pragma HLS pipeline II=2
         acc += in[i++] * a + 3;
      while(i < n);
   }
#elif defined(LP_RANGE_FOR)
   for(int x : lp_range{in, in + n})
#pragma HLS pipeline II=2
      acc += x * a + 3;
#elif defined(LP_DANGLING_ELSE)
   /* The user's else must stay on the user's if: the injected if carries its own else. */
   if(a != 0)
      for(int i = 0; i < n; ++i)
#pragma HLS pipeline II=2
         acc += in[i] * a + 3;
   else
      acc = -1;
#endif
   return acc;
}
