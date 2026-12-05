int top(const int data[16]);
int main()
{
   int d[16];
   for(int i = 0; i < 16; i++)
      d[i] = i * 3 - 7;
   // row d[6] & 3 = 3, in the odd bank: x[0] - x[3] + d[12] + 2 d[13] + 3 d[14] + 4 d[15]
   return top(d) == 332 ? 0 : 1;
}
