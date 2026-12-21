int top_int(int* p, unsigned i);

int main()
{
   int p[8];
   unsigned i;
   int sum = 0;
   for(i = 0; i < 8; ++i)
   {
      p[i] = (int)(i * 10);
   }
   for(i = 0; i < 12; ++i)
   {
      sum += top_int(p, i);
   }
   return sum == 0;
}
