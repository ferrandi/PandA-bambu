int top_int_read(const int* p, unsigned i);

int main()
{
   int p[8];
   unsigned i;
   int sum = 0;
   for(i = 0; i < 8; ++i)
   {
      p[i] = (int)(i * 10 + 1);
   }
   for(i = 0; i < 8; ++i)
   {
      sum += top_int_read(p, i);
   }
   return sum == 0;
}
