// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef AC_CHANNEL_STATIC_BUFFER_H
#define AC_CHANNEL_STATIC_BUFFER_H

#include <ac_channel.h>
#include <ac_int.h>

typedef ac_int<16, false> elem_t;

#define STATIC_BUFFER_SIZE 8
#define STATIC_BUFFER_ITERATIONS 64

#ifdef POINTER_BUFFER
void static_buffer(ac_channel<elem_t>& in, ac_channel<elem_t>& out, elem_t buf[STATIC_BUFFER_SIZE]);
#else
void static_buffer(ac_channel<elem_t>& in, ac_channel<elem_t>& out);
#endif

#endif
