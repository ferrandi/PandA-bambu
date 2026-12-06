int top(const char data[8], unsigned start);
int main()
{
   const unsigned start[4] = {1, 3, 0, 2};
   const int zeroAt[4] = {4, 6, 5, 2};
   // strlen(&loc[start]) + 10 * strlen(&loc[1])
   const int expected[4] = {3 + 30, 3 + 50, 5 + 40, 0 + 10};
   int err = 0;
   for(int t = 0; t < 4; t++)
   {
      char d[8];
      for(int i = 0; i < 8; i++)
         d[i] = i == zeroAt[t] ? 0 : static_cast<char>('a' + i);
      err += top(d, start[t]) != expected[t];
   }
   return err;
}
