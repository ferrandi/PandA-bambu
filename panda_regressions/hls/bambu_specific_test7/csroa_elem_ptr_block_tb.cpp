int top(const int data[16]);
int main()
{
   int d[16];
   for(int i = 0; i < 16; i++)
      d[i] = i * 3 - 7;
   // x[0] - x[1] + loc[1] + 10 * loc[2] + 100 * loc[3] = -7 - (-4) + 20 + 230 + 2600
   return top(d) == 2847 ? 0 : 1;
}
