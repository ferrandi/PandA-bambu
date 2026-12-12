// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef AC_CHANNEL_STATIC_STATE_H
#define AC_CHANNEL_STATIC_STATE_H

#include <ac_channel.h>
#include <ac_int.h>

typedef ac_int<16, false> elem_t;

#define STATIC_STATE_WIDTH 5
#define STATIC_STATE_ITERATIONS 64

void static_state(ac_channel<elem_t>& in, ac_channel<elem_t>& out);

#endif
