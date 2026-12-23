/* An int pointer moved forward and then indexed with offsets that can be negative: the byte offsets wrap as signed
 * values of the pointer width, so the inferred array covers bytes 8 to 24 of the parameter. */
int top_int_offset(int* p, unsigned i)
{
   int* q = p + 4;
   return q[(int)(i & 3) - 2] + q[-(int)(i & 1)];
}
