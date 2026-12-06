int top(const char data[8]);
int main()
{
   // The terminator in loc[2], loc[4] and loc[3]: the string at &loc[1] is 1, 3 and 2 characters long.
   const int zeroAt[3] = {2, 4, 3};
   const int expected[3] = {1, 3, 2};
   int err = 0;
   for(int t = 0; t < 3; t++)
   {
      char d[8];
      for(int i = 0; i < 8; i++)
         d[i] = i == zeroAt[t] ? 0 : static_cast<char>('a' + i);
      err += top(d) != expected[t];
   }
   return err;
}
