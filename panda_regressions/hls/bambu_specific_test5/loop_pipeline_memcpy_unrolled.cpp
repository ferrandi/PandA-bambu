/* A short copy in a loop. With two source files LLVM optimizes again after the copy has become a loop: it unrolls it
 * in the outer loop, and deletes the copies of the first two elements, which are overwritten. The copy of the third
 * one is left in the outer loop, where it reads what an earlier iteration has written: it must wait for that store.
 * Second file: loop_pipeline_memcpy_unrolled_b.cpp. Testbench: tb_loop_pipeline_memcpy_unrolled.cpp. */

static int lp_cpy_rows[32][4];
/* most rows are copied from the one just written */
static const unsigned char lp_cpy_from[32] = {0,  0, 1,  2,  3,  0,  5,  6, 7,  8,  2,  10, 11, 12, 13, 14,
                                              15, 9, 17, 18, 19, 20, 21, 3, 23, 24, 25, 26, 27, 28, 29, 30};

extern "C" int lp_cpy_unrolled(int n, int x)
{
   lp_cpy_rows[0][0] = x;
   lp_cpy_rows[0][1] = x + 1;
   lp_cpy_rows[0][2] = x + 2;
   for(int k = 1; k < 32; ++k)
   {
      __builtin_memcpy(lp_cpy_rows[k], lp_cpy_rows[lp_cpy_from[k]], 3 * sizeof(int));
      lp_cpy_rows[k][0] = k;
      lp_cpy_rows[k][1] = k ^ x;
   }
   return lp_cpy_rows[n][2] * 3 + lp_cpy_rows[n][0] + lp_cpy_rows[n][1] + lp_cpy_rows[31][2];
}
