#!/usr/bin/env bash
# Print the Ramulator 2 prefix shipped with a Bambu installation
# (PANDA_BUILD_RAMULATOR) and exit 0, or exit 1 when it ships none.
#
# Usage: find-shipped-ramulator.sh BAMBU_PREFIX
#
# The prefix is <libdir>/panda/ramulator, where <libdir> is lib, lib64 or a
# multiarch directory such as lib/x86_64-linux-gnu. When several exist, the
# choice matches the installed MDPI Makefile (etc/libmdpi/Makefile.mk) and
# shipped_ramulator() in the Python regression drivers: lib* before lib/*,
# each sorted byte-wise, first one with include/ramulator/base/config.h and
# libramulator.so under its lib, lib64 or lib/<multiarch> directory.
set -euo pipefail
shopt -s nullglob
export LC_ALL=C

(( $# == 1 )) || { echo "Usage: $0 BAMBU_PREFIX" >&2; exit 2; }
for config in "$1"/lib*/panda/ramulator/include/ramulator/base/config.h \
   "$1"/lib/*/panda/ramulator/include/ramulator/base/config.h; do
   prefix=${config%/include/ramulator/base/config.h}
   found=false
   for library in "$prefix"/lib/libramulator.so "$prefix"/lib64/libramulator.so "$prefix"/lib/*/libramulator.so; do
      if [[ -f "$library" ]]; then found=true; break; fi
   done
   $found || continue
   prefix=$(cd -- "$prefix" && pwd -P)
   printf '%s\n' "$prefix"
   exit 0
done
exit 1
