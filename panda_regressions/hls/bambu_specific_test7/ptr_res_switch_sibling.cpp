// A switch picks the parameter a load reads from. a[i] and m[k][i] are GEPs of different source
// types, so InstCombine cannot fold them into a phi of the parameters: each case keeps its GEP
// before `br MergeBB` and the load goes through a phi of those GEPs. PointerResolutionPass must
// resolve that phi into one load per parameter; left in place, the shared load makes bambu stop
// with "parameters 'a' and 'm' share a memory operation".
#define N 16
int top(const int sel[N], const int a[N], const int m[2][N], const int b[N], int out[N])
{
   int acc = 0;
   for(int i = 0; i < N; i++)
   {
      int x;
      switch(sel[i] & 3)
      {
         case 0:
            x = a[i];
            break;
         case 1:
            x = m[0][i];
            break;
         case 2:
            x = m[1][i];
            break;
         default:
            x = b[i];
            break;
      }
      out[i] = x * i;
      acc += x;
   }
   return acc;
}
