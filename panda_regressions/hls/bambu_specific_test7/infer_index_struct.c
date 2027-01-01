/* A plain struct pointer accessed with a variable index: the size of the inferred array interface comes from the
 * range of the index (i & 3), so it covers four elements and not just the one the pointer type gives. Compiled with
 * -DUNBOUNDED_INDEX, the index has no bound and steps over whole elements, so bambu has to stop with a diagnostic even
 * though the structure contains an array. */
struct R
{
   int a;
   int b;
   int c[2];
};

int top_struct(struct R* out, int i, int x)
{
   struct R s = {0};
   s.b = x;
   s.c[1] = x + 1;
#ifdef UNBOUNDED_INDEX
   out[i] = s;
#else
   out[i & 3] = s;
#endif
   return s.b;
}
