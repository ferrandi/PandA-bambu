int top(const char data[8], const int wdata[8]);
int main()
{
   const int zeroAt[3] = {4, 7, 3};
   const int len[3] = {1, 4, 0}; // characters from &loc[3]
   int err = 0;
   for(int t = 0; t < 3; t++)
   {
      char d[8];
      int w[8];
      for(int i = 0; i < 8; i++)
      {
         d[i] = i == zeroAt[t] ? 0 : static_cast<char>('a' + i);
         w[i] = 5 * i + t;
      }
      // w[0] - w[1] + loc[2] + 100 * strlen(&loc[3])
      err += top(d, w) != w[0] - w[1] + d[2] + 100 * len[t];
   }
   return err;
}
