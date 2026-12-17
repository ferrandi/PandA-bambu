// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef AC_CHANNEL_MOVING_AVERAGE_H
#define AC_CHANNEL_MOVING_AVERAGE_H

#include <ac_channel.h>
#include <ac_int.h>

typedef ac_int<16, false> elem_t;

#ifndef MOVING_AVERAGE_DEPTH
#define MOVING_AVERAGE_DEPTH 5
#endif
#define MOVING_AVERAGE_ITERATIONS 64

void moving_average(ac_channel<elem_t>& in, ac_channel<elem_t>& out);

#endif
