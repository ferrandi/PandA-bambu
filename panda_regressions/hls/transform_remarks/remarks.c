/* Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it> */
/* What bambu says at -v4 about the front-end transformations it could not apply, and about the loops it does not
 * pipeline: see test_bambu_remarks.py. */
#warning "transform-remarks-test: compiler output marker"

struct pair
{
   int a;
   int b;
};
static struct pair s;
static struct pair t;

/* The pipelining unrolls every loop, but this one keeps a factor of 2: function-pipeline. */
static int pipelined(const int a[8])
{
#pragma HLS pipeline
   int r = 0;
#pragma HLS unroll factor=2
   for(int i = 0; i < 8; i++)
      r += a[i];
   return r;
}

/* Never called by the top function: its partitioning request is ignored (array-partition). */
int unused(const int* a, int k)
{
   int buf[8];
#pragma HLS array_partition variable=buf complete
   for(int i = 0; i < 8; i++)
      buf[i] = a[i] + k;
   return buf[k & 7];
}

int top(int x, const int a[8], const float c[32], float y)
{
   /* A static array written in a loop: static-state-promotion. */
   static int hist[16];
   int acc = 0;
   for(int i = 0; i < 16; i++)
   {
      hist[(x + i) & 15] += x;
      acc += hist[i];
   }
   /* A whole struct copy: static-field-split. */
   s.a += x;
   s.b ^= x;
   t = s;
   /* A partitioned array indexed at run time by a loop counter: array-partition, any bank, unroll the loop; the
      index (i + x) & 7 keeps x once unrolled, and gets no advice. */
   int buf[8];
#pragma HLS array_partition variable=buf complete
   for(int i = 0; i < 8; i++)
      buf[i] = a[i] + x;
   for(int i = 0; i < 8; i++)
      acc += buf[i] * buf[(i + x) & 7];
   /* A recurrence through a floating point multiply-add: not pipelined, minII reaches maxII. */
   float h = 0;
   for(int i = 0; i < 32; i++)
      h = h * y + c[i];
   /* A loop with another loop inside: not considered for loop pipelining. */
   for(int i = 0; i < 4; i++)
      for(int j = 0; j < 4; j++)
         acc ^= a[(i + j) & 7] * j;
   return acc + t.a + t.b + pipelined(a) + (int)h;
}
