int top(const int data[8]);
int main()
{
   int d[8];
   for(int i = 0; i < 8; i++)
      d[i] = i * 5; // v = d[0] = 0, a[3] = 15
   return top(d) == 15 ? 0 : 1;
}
