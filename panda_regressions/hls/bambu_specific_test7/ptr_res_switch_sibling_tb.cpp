#define N 16
int top(const int sel[N], const int a[N], const int m[2][N], const int b[N], int out[N]);
int main()
{
   int sel[N], a[N], m[2][N], b[N], out[N];
   for(int i = 0; i < N; i++)
   {
      sel[i] = i * 7 + 3; // every case and the default are taken
      a[i] = i;
      m[0][i] = 3 * i - 5;
      m[1][i] = 100 - i;
      b[i] = i * i;
   }
   int acc = top(sel, a, m, b, out);
   int sum = 0;
   for(int i = 0; i < N; i++)
      sum += out[i];
   return acc == 708 && sum == 6080 ? 0 : 1;
}
