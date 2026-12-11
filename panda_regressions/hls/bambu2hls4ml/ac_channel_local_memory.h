// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef AC_CHANNEL_LOCAL_MEMORY_H
#define AC_CHANNEL_LOCAL_MEMORY_H

#include <ac_channel.h>
#include <ac_int.h>

#define LOCAL_MEMORY_ITERATIONS 48

#if defined(LOCAL_MEMORY_NB_READ)
typedef ac_int<16, false> elem_t;
void local_memory(ac_channel<elem_t>& in, ac_channel<elem_t>& out);
#elif defined(LOCAL_MEMORY_WAR)
struct pix_t
{
   int a;
   int b;
   int c;
};
void local_memory(ac_channel<pix_t>& in, ac_channel<int>& out);
#else
struct pack_t
{
   unsigned v[4];
};
void local_memory(ac_channel<pack_t>& in, ac_channel<pack_t>& out);
#endif

#endif
