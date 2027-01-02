/* The loop that copies an object: no element depends on the ones before it, also when the two sides are the same object,
 * so an iteration does not wait for the store of the previous one. The function is selected with --top-fname, and the
 * testbench with --extra-cc-options=-DLP_CPY_CHAIN. Testbench: tb_loop_pipeline_memcpy.cpp. */

struct lp_cpy_record
{
   char s[25];
};

static struct lp_cpy_record lp_cpy_first, lp_cpy_second;
static struct lp_cpy_record lp_cpy_list[6];

#if defined(LP_CPY_CHAIN)
/* every copy reads what the one before has written: an execution of the inner loop starts after the last store of the
 * previous one */
extern "C" int lp_cpy_chain(int step, int i, int x)
{
   lp_cpy_list[0].s[i] = x;
   lp_cpy_list[0].s[24] = x + i;
   for(int k = 0; k + step < 6; k += step)
   {
      lp_cpy_list[k + step] = lp_cpy_list[k];
   }
   return lp_cpy_list[5].s[i] * 3 + lp_cpy_list[5].s[24] + lp_cpy_list[4].s[i] * 5;
}
#else
/* the source can be the destination */
extern "C" int lp_cpy_same(int same, int i, int x)
{
   const struct lp_cpy_record* p = same ? &lp_cpy_second : &lp_cpy_first;
   lp_cpy_first.s[i] = x;
   lp_cpy_second.s[i] = x + 7;
   lp_cpy_second = *p;
   return lp_cpy_second.s[i] * 3 + lp_cpy_second.s[24] + lp_cpy_second.s[0] * 5;
}
#endif
