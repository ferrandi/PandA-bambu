int top(const char data[8]);
int main()
{
   // The terminator in loc[3], loc[6] (in the other block) and loc[5]: 1, 4 and 3 characters from &loc[2].
   const int zeroAt[3] = {3, 6, 5};
   const int expected[3] = {1, 4, 3};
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
