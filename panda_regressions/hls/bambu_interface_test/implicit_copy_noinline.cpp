// Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
#include "implicit_copy_noinline.h"

void implicit_copy_noinline(pack* in, pack* out)
{
   pack local = *in;
   local.data[0] += 1;
   *out = local;
}
