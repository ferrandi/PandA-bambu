// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef AC_CHANNEL_STATIC_NEST_H
#define AC_CHANNEL_STATIC_NEST_H

#include <ac_channel.h>
#include <ac_int.h>

typedef ac_int<16, false> elem_t;

#define STATIC_NEST_ROWS 8
#define STATIC_NEST_COLS 8

void static_nest(ac_channel<elem_t>& in, ac_channel<elem_t>& out);

#endif
