/* The second file of loop_pipeline_memcpy_unrolled.cpp: it is not used, it makes bambu link the two files and optimize
 * them together. */
extern "C" int lp_cpy_unused(int x)
{
   return x * 3 + 1;
}
