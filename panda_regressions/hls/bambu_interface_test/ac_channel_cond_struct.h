// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef AC_CHANNEL_COND_STRUCT_H
#define AC_CHANNEL_COND_STRUCT_H

#include <ac_channel.h>
#include <ac_fixed.h>

#ifdef COND_STRUCT_INT
typedef int elem_t;
typedef long long acc_t;
#else
typedef ac_fixed<16, 6, true> elem_t;
typedef ac_fixed<24, 10, true> acc_t;
#endif

// Stream payloads made of arrays, like the hls4ml packs. ac_fixed is not trivially copyable, so the copies the
// compiler generates for the struct are element-wise loops: with COND_STRUCT_IMPLICIT they are left to the compiler
// (the copy loops must then be removed or unrolled by the frontend), otherwise they are unrolled by hand.
template <unsigned N>
struct pack_t
{
   elem_t data[N];
#ifndef COND_STRUCT_IMPLICIT
   pack_t() = default;
   pack_t(const pack_t& other)
   {
#pragma clang loop unroll(full)
      for(unsigned i = 0; i < N; ++i)
      {
         data[i] = other.data[i];
      }
   }
   pack_t& operator=(const pack_t& other)
   {
#pragma clang loop unroll(full)
      for(unsigned i = 0; i < N; ++i)
      {
         data[i] = other.data[i];
      }
      return *this;
   }
#endif
};

typedef pack_t<2> pixel_t;
typedef pack_t<4> result_t;

#define COND_STRUCT_ITERATIONS 20

void cond_struct(ac_channel<pixel_t>& in, ac_channel<result_t>& out);

#endif
