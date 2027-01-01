/* Structures copied from and to a byte buffer at any offset, and an array field of a packed structure zeroed: the
 * memory intrinsics are expanded with accesses that the alignment of the interface allows. The function is selected
 * with --top-fname and, unless it is struct_copy_array, with -DCOPY_AXI or -DPACKED_ZERO. */
struct Record
{
   int a;
   int v[3];
};

struct __attribute__((packed)) Packet
{
   unsigned char id;
   int v[3];
};

#if defined(COPY_AXI)
#pragma HLS interface port = buf mode = m_axi offset = direct
extern "C" int __attribute__((noinline)) struct_copy_axi(unsigned char* buf, unsigned i, unsigned o, int x)
{
   Record r;
   __builtin_memcpy(&r, buf + (i & 15), sizeof r);
   r.v[x & 1] += x;
   __builtin_memcpy(buf + (o & 15), &r, sizeof r);
   return r.a ^ r.v[i & 1];
}
#elif defined(PACKED_ZERO)
#pragma HLS interface port = p mode = m_axi offset = direct
extern "C" int __attribute__((noinline)) packed_array_zero(Packet* p, unsigned i)
{
   __builtin_memset(p[i & 1].v, 0, sizeof p->v);
   return p[i & 1].id;
}
#else
extern "C" int __attribute__((noinline)) struct_copy_array(unsigned char buf[32], unsigned i, unsigned o, int x)
{
   Record r;
   __builtin_memcpy(&r, buf + (i & 15), sizeof r);
   r.v[x & 1] += x;
   __builtin_memcpy(buf + (o & 15), &r, sizeof r);
   return r.a ^ r.v[i & 1];
}
#endif

#ifdef __BAMBU_SIM__
#include <mdpi/mdpi_user.h>
#endif

int main()
{
   unsigned char buf[32], expected[32];
   int errors = 0;
   for(unsigned t = 0; t < 8; ++t)
   {
      for(unsigned k = 0; k < sizeof buf; ++k)
      {
         buf[k] = expected[k] = (unsigned char)(k * 11 + t);
      }
#ifdef __BAMBU_SIM__
      m_param_alloc(0, sizeof buf);
#endif
#if defined(PACKED_ZERO)
      const unsigned first = (t & 1) * sizeof(Packet);
      for(unsigned k = 1; k < sizeof(Packet); ++k)
      {
         expected[first + k] = 0;
      }
      errors += packed_array_zero((Packet*)buf, t) != expected[first];
#else
      const unsigned i = t * 3 + 1, o = t * 5 + 2;
      const int x = (int)t * 37 - 5;
      unsigned w[4] = {0, 0, 0, 0};
      for(unsigned k = 0; k < 16; ++k)
      {
         w[k / 4] |= (unsigned)expected[(i & 15) + k] << (k % 4 * 8);
      }
      w[1 + (x & 1)] += (unsigned)x;
      for(unsigned k = 0; k < 16; ++k)
      {
         expected[(o & 15) + k] = (unsigned char)(w[k / 4] >> (k % 4 * 8));
      }
#if defined(COPY_AXI)
      errors += struct_copy_axi(buf, i, o, x) != (int)(w[0] ^ w[1 + (i & 1)]);
#else
      errors += struct_copy_array(buf, i, o, x) != (int)(w[0] ^ w[1 + (i & 1)]);
#endif
#endif
      for(unsigned k = 0; k < sizeof buf; ++k)
      {
         errors += buf[k] != expected[k];
      }
   }
   return errors != 0;
}
