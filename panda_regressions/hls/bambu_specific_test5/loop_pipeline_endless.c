extern void abort(void);
extern void exit(int);

__attribute__((noinline)) void lp_endless_check(int value)
{
   static int expected = 11;
   if(value != expected++)
   {
      abort();
   }
   if(expected == 20)
   {
      exit(0);
   }
}

/* The loop is one basic block that only branches to itself: the program ends inside the function that it calls. The
   controller of a pipelined loop needs an exit, so without a request the loop is not pipelined, and with one bambu
   stops, unless the plain schedule is already as fast as the pipeline. */
__attribute__((noinline)) void lp_endless(int value)
{
   while(1)
   {
#ifdef LP_ENDLESS_PIPELINE
#pragma HLS pipeline II = 1
#endif
      lp_endless_check(++value);
   }
}

int main(void)
{
   lp_endless(10);
   return 0;
}
