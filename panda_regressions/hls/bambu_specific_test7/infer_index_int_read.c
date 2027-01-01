/* A read-only int pointer accessed with a masked index: without the index range, the inferred interface was the scalar
 * protocol 'none', which always returns the first element. */
int top_int_read(const int* p, unsigned i)
{
   return p[i & 7] + p[5];
}
