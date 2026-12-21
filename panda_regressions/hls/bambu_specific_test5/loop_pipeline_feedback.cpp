/* A value carried from one iteration to the next that is ready too late for the next iteration: the scheduler starts
 * the operation that uses it later in its own iteration instead of giving up the II. The variant is selected with
 * --extra-cc-options=-DLP_<variant>. Testbench: tb_loop_pipeline_feedback.cpp. */

/* register: prev is produced late (two products) and used at the start of the next iteration, so the PHI moves to a
 * later stage */
extern "C" int lp_fb_register(int a, int n)
{
   int prev = 1, acc = 0, x = a;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_II3)
#pragma HLS pipeline II=3
#else
#pragma HLS pipeline II=2
#endif
      acc += prev ^ i;
      x = x + 3;
      prev = x * x * 7 + 3;
   }
   return acc;
}

/* memory: the slot read at p takes a value ready late; when c == d at run time, iteration i+1 reads the slot that
 * iteration i stored, so the load of iteration i+1, a user that is not a PHI, must follow that store, which the
 * compiler cannot see. II=2 holds with clang 11 and 13, which this suite uses: there buf is in distributed RAM. With
 * clang 16 and later its zero initialization is written byte by byte, buf goes to a block RAM with a 2-cycle read,
 * and the load-store-load chain needs II=3 */
extern "C" int lp_fb_memory(int n, unsigned c, unsigned d)
{
   unsigned short buf[8] = {0};
   int s = 0;
   unsigned p = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_II3)
#pragma HLS pipeline II=3
#else
#pragma HLS pipeline II=2
#endif
      s += buf[p];
      buf[(p + c) & 7] = (unsigned short)(i * i * 7 + (i >> 2) + 3);
      p = (p + d) & 7;
   }
   return s + buf[5];
}

/* memory, forwarded: iteration i+1 reads the slot iteration i stored and the compiler sees it, so the value goes
 * through a register PHI */
extern "C" int lp_fb_forward(int n)
{
   int buf[10] = {0};
   int s = 0;
   unsigned p = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_II3)
#pragma HLS pipeline II=3
#else
#pragma HLS pipeline II=2
#endif
      s += buf[p];
      const unsigned q = p == 9 ? 0 : p + 1;
      buf[q] = i * i * 7 + 3;
      p = q;
   }
   return s + buf[5];
}

/* output: two stores to slots known only at run time; when c == 1 the late store of iteration i and the early store
 * of iteration i+1 write the same slot, so the virtual PHI that orders the stores, and the early store with it, start
 * later in their own iteration */
extern "C" int lp_fb_output(int n, unsigned c)
{
   unsigned short buf[8] = {0};
   unsigned p = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_II3)
#pragma HLS pipeline II=3
#else
#pragma HLS pipeline II=2
#endif
      buf[p] = (unsigned short)(i + 1);
      buf[(p + c) & 7] = (unsigned short)(i * i * 7 + (i >> 2) + 3);
      p = (p + 1) & 7;
   }
   int s = 0;
   for(int k = 0; k < 8; ++k)
   {
      s += buf[k] * (k + 1);
   }
   return s;
}

/* early: the next x comes from two chained reads of buf at addresses of i, which does not depend on x, so x is
 * ready late and the PHI moves to a later stage; in that schedule x is ready before the stage of its PHI, where the
 * FSM would read the copy of another iteration, so the producer of x is postponed as well. II=2 only */
extern "C" int lp_fb_early(int n, int c)
{
   int buf[16];
   for(int k = 0; k < 16; ++k)
   {
      buf[k] = (k * c) & 15;
   }
   int x = 0, s = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=2
      s += buf[x & 15];
      x = buf[buf[i & 15] & 15] + i;
   }
   return s + x;
}

/* offset: x reaches an add that waits for a product only through cheap logic, so its PHI starts with that add, off a
 * stage boundary (step 3 at II=4 and II=5); the next x, two chained reads of buf, ends in the next stage, where the
 * FSM takes the copy of the previous iteration */
extern "C" int lp_fb_offset(int n, int m)
{
   int buf[16];
   for(int k = 0; k < 16; ++k)
   {
      buf[k] = (k * m) & 15;
   }
   int x = 1, s = 0;
   for(int i = 0; i < n; ++i)
   {
#if defined(LP_II5)
#pragma HLS pipeline II=5
#else
#pragma HLS pipeline II=4
#endif
      s += (i * m) + (x | 1);
      x = buf[buf[i & 15]] + i;
   }
   return s + x;
}

static void __attribute__((noinline)) lp_fb_put(int* a, int k, int v)
{
   a[k] = v;
}

static int __attribute__((noinline)) lp_fb_get(const int* a, int k)
{
   return a[k];
}

static inline __attribute__((always_inline)) int lp_fb_mix(int t, int i)
{
   t = t * t + i;
   t = t * (t + 3) + 1;
   t = t * (t ^ 5) + i;
   t = t * (t + 7) + 2;
   return t;
}

/* call: a call writes the slot of buf that the next iteration reads, with a load or, with LP_CALL_READ, through
 * another call. The value written takes four products, so the call ends late in its iteration while the read starts
 * early: the read of iteration i+1 is postponed after the call of iteration i. Only the feedback edge from the call to
 * the read carries this order; the call is not the source the virtual PHI of buf keeps. II=6, II=7 with LP_CALL_READ */
extern "C" int lp_fb_call(int n, int c)
{
   int buf[16];
   for(int k = 0; k < 16; ++k)
   {
      buf[k] = k * c;
   }
   int s = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline
#if defined(LP_CALL_READ)
      int v = lp_fb_get(buf, (i + 15) & 15);
#else
      int v = buf[(i + 15) & 15];
#endif
      lp_fb_put(buf, i & 15, v + lp_fb_mix(i * 13 + c, i));
      s += lp_fb_mix(v, i);
   }
   return s;
}
