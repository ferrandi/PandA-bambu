/* memset, memcpy and memmove are expanded after the loops of a pipelined function or loop are unrolled: they are
 * expanded without loops there. A structure is set, and copied into another one, field by field, without a loop, also
 * elsewhere. The function is selected with --top-fname, and the testbench with --extra-cc-options=-DLP_MEM_<variant>. Testbench:
 * tb_loop_pipeline_memset.cpp. */

/* pipelined function: the array zeroed with = {0} is set by stores, not by a loop */
extern "C" int lp_mem_function(int x, unsigned c)
{
#pragma HLS pipeline II = 8
   unsigned short buf[8] = {0};
   buf[c & 7] = x;
   buf[(c + 3) & 7] += x;
   return buf[(c + 1) & 7] + buf[x & 7];
}

/* pipelined loop: an array zeroed in its body */
extern "C" int lp_mem_loop(int n, unsigned c)
{
   int s = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II = 6
      unsigned short buf[8] = {0};
      buf[(i + c) & 7] = i;
      s += buf[(c + 1) & 7] + buf[i & 7];
   }
   return s;
}

struct lp_mem_record
{
   int a;
   short b;
   char c[6];
};

static struct lp_mem_record lp_mem_last;

/* a structure, zeroed and copied into another one: field by field, no loop */
extern "C" int lp_mem_struct(int x)
{
   const int last = lp_mem_last.a + lp_mem_last.b + lp_mem_last.c[x & 3];
   struct lp_mem_record s = {0};
   s.c[x & 3] = x;
   s.b = x;
   lp_mem_last = s;
   return last + s.c[(x + 1) & 3];
}

/* pipelined function: a structure copied through a pointer, whose accesses have one size, is copied byte by byte. It is
 * a loop elsewhere, but not here */
extern "C" int lp_mem_struct_pointer(int x, struct lp_mem_record* out)
{
#pragma HLS pipeline II = 24
   struct lp_mem_record s = {0};
   s.c[x & 3] = x;
   s.b = x;
   *out = s;
   /* the multiplications make the function longer than the II */
   unsigned r = s.c[(x + 1) & 3] + 3;
   r = r * r + 1;
   r = r * r + 2;
   r = r * r + 3;
   r = r * r + 4;
   r = r * r + 5;
   r = r * r + 6;
   return r & 1023;
}

/* a structure copied into an element of a pointer argument: the interface takes accesses of one size, so it is not
 * copied field by field */
extern "C" int lp_mem_interface(struct lp_mem_record out[4], int i, int x)
{
   struct lp_mem_record s = {0};
   s.c[x & 3] = x;
   s.b = x;
   out[i & 3] = s;
   return s.a + s.b;
}

/* pipelined function: an overlapping memmove is expanded without a loop too */
extern "C" int lp_mem_move(int x, unsigned c)
{
#pragma HLS pipeline II = 8
   int buf[4];
   for(int k = 0; k < 4; ++k)
   {
      buf[k] = x + k;
   }
   buf[c & 3] = c;
   __builtin_memmove(buf + 1, buf, 3 * sizeof(int));
   return buf[(c + 1) & 3] + buf[x & 3];
}

/* the loop keeps the function from being pipelined: the memset stays a loop too, instead of 256 stores */
extern "C" int lp_mem_disabled(int n, unsigned c)
{
#pragma HLS pipeline II = 8
   int buf[256] = {0};
   int sum = 0;
   for(unsigned k = 0; k < n + 5u; ++k)
   {
      buf[(n * k) & 255] += k;
      sum += buf[(k * c) & 255];
   }
   return sum;
}

/* the memset of 1500 bytes needs a loop, so the function is not pipelined: the other one stays a loop too */
extern "C" int lp_mem_long(int x, unsigned c)
{
#pragma HLS pipeline II = 8
   int buf[256] = {0};
   unsigned char bytes[1500] = {0};
   bytes[x & 1023] = c;
   buf[c & 255] = bytes[(x + 1) & 1023];
   buf[x & 255] += c;
   return buf[(c + 1) & 255];
}

static const int lp_mem_values[64] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};

/* a constant table copied into a part of an array, in a loop: it is not the initialization of the array, so the copy
 * stays a loop */
extern "C" int lp_mem_table(int n, unsigned c)
{
   int sum = 0;
   for(int k = 0; k < n; ++k)
   {
      int buf[128];
      __builtin_memcpy(buf, lp_mem_values, sizeof lp_mem_values);
      sum += buf[(c + k) & 63];
   }
   return sum;
}
