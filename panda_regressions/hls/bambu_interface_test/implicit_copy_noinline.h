// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#ifndef IMPLICIT_COPY_NOINLINE_H
#define IMPLICIT_COPY_NOINLINE_H

#include <ac_fixed.h>

// ac_fixed is not trivially copyable: the copy members the compiler generates for pack are element-wise loops, listed
// in architecture.xml for the CSROA plugin. Built with -fno-inline they stay calls that receive the interface pointers.
struct pack
{
   ac_fixed<16, 6, true> data[4];
};

void implicit_copy_noinline(pack* in, pack* out);

#endif
