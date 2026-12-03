#!/usr/bin/env bash
# Print the Ramulator 2 prefix shipped with a Bambu installation
# (PANDA_BUILD_RAMULATOR) and exit 0, or exit 1 when it ships none.
#
# Usage: find-shipped-ramulator.sh BAMBU_PREFIX
#
# The prefix is <libdir>/panda/ramulator, where <libdir> is lib, lib64 or a
# multiarch directory such as lib/x86_64-linux-gnu. Keep in sync with
# shipped_ramulator() in the Python regression drivers.
set -euo pipefail
shopt -s nullglob

(( $# == 1 )) || { echo "Usage: $0 BAMBU_PREFIX" >&2; exit 2; }
for library in "$1"/lib*/panda/ramulator/lib/libramulator.so "$1"/lib/*/panda/ramulator/lib/libramulator.so; do
   prefix=$(cd -- "${library%/lib/libramulator.so}" && pwd -P)
   printf '%s\n' "$prefix"
   exit 0
done
exit 1
