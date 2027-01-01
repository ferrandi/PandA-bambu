int top_array_ref(int (&a)[8], int (*b)[4], unsigned n);

int main()
{
   int a[8];
   int b[4];
   int sum = 0;
   for(int i = 0; i < 8; ++i)
   {
      a[i] = i * 10 + 1;
   }
   for(int i = 0; i < 4; ++i)
   {
      b[i] = i + 100;
   }
   sum += top_array_ref(a, &b, 8);
   sum += top_array_ref(a, &b, 3);
   return sum == 0;
}
