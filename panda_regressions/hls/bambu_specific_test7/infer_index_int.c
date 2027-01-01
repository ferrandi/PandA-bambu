/* A plain int pointer read and written with masked indexes and a constant index beyond the first element: the inferred
 * interface is an array of eight ints, not a scalar protocol that ignores the address. Compiled with
 * -DUNBOUNDED_INDEX, the index has no bound and bambu has to stop with a diagnostic. */
int top_int(int* p, unsigned i)
{
#ifdef UNBOUNDED_INDEX
   p[i] += 1;
   return p[i + 1];
#else
   p[i & 7] += 1;
   return p[(i + 1) & 7] + p[5];
#endif
}
