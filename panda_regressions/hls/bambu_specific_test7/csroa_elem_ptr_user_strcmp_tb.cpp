int top(const char data[8]);
static int ref(const char* a, const char* b)
{
   int n = 0;
   while(a[n] && a[n] == b[n])
      n++;
   return a[n] - b[n];
}
int main()
{
   const char cases[3][8] = {{'x', 'a', 'b', 0, 'a', 'b', 0, 'y'},
                             {'x', 'a', 'b', 'c', 'a', 'b', 'd', 0},
                             {'x', 'q', 0, 'z', 'q', 'r', 0, 'y'}};
   int err = 0;
   for(int t = 0; t < 3; t++)
      err += top(cases[t]) != ref(&cases[t][1], &cases[t][4]);
   return err;
}
