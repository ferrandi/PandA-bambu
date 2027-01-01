// A reference and a pointer to an array, indexed by loops with a runtime bound: the declared array extent covers the
// variable index, so the inferred interfaces keep the size of the arrays and bambu reports nothing.
int top_array_ref(int (&a)[8], int (*b)[4], unsigned n)
{
   int s = 0;
   for(unsigned k = 0; k < n; ++k)
   {
      s += a[k];
   }
   for(unsigned k = 0; k < n / 2; ++k)
   {
      s += b[0][k];
   }
   return s;
}
