#!/usr/bin/env python3
"""Require at least the given number of array memories in the generated design, all accessed with a single data size
(SDS)."""

from pathlib import Path
import re
import sys


def main() -> int:
    minimum = int(sys.argv[1]) if len(sys.argv) > 1 else 1
    rtl = Path("top.v")
    if rtl.is_symlink() or not rtl.is_file():
        raise SystemExit("generated top RTL is missing or unsafe")
    text = rtl.read_text(encoding="utf-8", errors="strict")
    memories = re.findall(r"^\s*(ARRAY_1D_STD_\w+)\s*#\s*\(", text, re.MULTILINE)
    if len(memories) < minimum:
        raise SystemExit(f"expected at least {minimum} array memories, found {len(memories)}: {' '.join(memories)}")
    not_sds = [m for m in memories if not m.endswith("_SDS")]
    if not_sds:
        raise SystemExit(f"array memories accessed with more than one data size: {' '.join(not_sds)}")
    print(f"SDS_ARRAYS_PASS memories={' '.join(memories)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
