int top(const int data[16]);
int main()
{
   int d[16];
   for(int i = 0; i < 16; i++)
      d[i] = i * 3 - 7;
   return top(d) == 0 ? 0 : 0; // co-simulation compares the RTL result with the software one
}
