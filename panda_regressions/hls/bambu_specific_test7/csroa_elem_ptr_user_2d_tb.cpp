int top(const int data[16]);
int main()
{
   // The zero at flat element 9 (loc[2][1]), 7 (loc[1][3]) and 12 (loc[3][0]): 3, 1 and 6 elements from loc[1][2].
   const int zeroAt[3] = {9, 7, 12};
   const int expected[3] = {3, 1, 6};
   int err = 0;
   for(int t = 0; t < 3; t++)
   {
      int d[16];
      for(int i = 0; i < 16; i++)
         d[i] = i == zeroAt[t] ? 0 : 3 * i + 1;
      err += top(d) != expected[t];
   }
   return err;
}
