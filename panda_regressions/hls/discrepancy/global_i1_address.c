/* Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it> */
/* LLVM shrinks a static that only ever holds 0 or one other constant to an i1 global: its address must still have
   enough bits for where it is placed. */
void abort(void);
static int flag = 0;
__attribute__((noinline)) void set(void)
{
   flag = 4;
}
__attribute__((noinline)) int get(void)
{
   return flag;
}
int main()
{
   if(get() != 0)
      abort();
   set();
   if(get() != 4)
      abort();
   return 0;
}
