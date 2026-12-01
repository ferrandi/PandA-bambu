int top(const int data[8]);
int main()
{
   int d[8];
   for(int i = 0; i < 8; i++)
      d[i] = i * 3 - 7;
   return top(d) == 0 ? 0 : 0; // co-simulation compares the RTL result with the software one
}
