#!/usr/bin/env python3
"""Require at most the given number of states in each controller of the generated design."""

from pathlib import Path
import re
import sys


def main() -> int:
    top, maximum = Path(sys.argv[1]), int(sys.argv[2])
    if top.is_symlink() or not top.is_file():
        raise SystemExit("generated RTL is missing or unsafe")
    text = top.read_text(encoding="utf-8", errors="strict")
    states = [int(s) for s in re.findall(r"\bS_(\d+)\s*=\s*\d+'b", text)]
    if not states:
        raise SystemExit("no controller found in the generated RTL")
    if max(states) + 1 > maximum:
        raise SystemExit(f"expected at most {maximum} states, found {max(states) + 1}")
    print(f"MAX_STATES_PASS states={max(states) + 1}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
