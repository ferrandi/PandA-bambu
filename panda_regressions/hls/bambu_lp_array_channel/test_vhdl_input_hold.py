#!/usr/bin/env python3
# Copyright (C) 2026 Politecnico di Milano
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Simulate in VHDL the calls of a function pipelined with II>1, whose arguments go through INPUT_HOLD cells.

VHDL does not allow a type conversion on the net that an output drives, so the net after an INPUT_HOLD must have the type
of the cell output, a std_logic_vector, also when the unit input is signed or unsigned.
"""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from test_global_pipeline_stall import report_case_results, run_parallel_cases
from test_timed_capture import resolve_parallelism


SOURCES = Path(__file__).resolve().parent
SCRATCH = Path(tempfile.gettempdir())
SIMULATOR = os.environ.get("LP_VHDL_SIMULATOR", "MODELSIM")
# Far above the cycles needed: a pipeline that never ends must not keep the simulation running
MAX_CYCLES = 20000
CASES = ("vhdl_input_hold",)


def check_input_holds(work):
    """Without an INPUT_HOLD before an input that needs a conversion, the simulation would prove nothing."""
    rtl = "\n".join(path.read_text(encoding="utf-8", errors="replace") for path in work.rglob("*.vhd"))
    driven = set(re.findall(r"\bout1\s*=>\s*(input_hold_\w+_out)\b", rtl))
    converted = set(re.findall(r"=>\s*(?:un)?signed\((input_hold_\w+_out)\)", rtl))
    if not driven & converted:
        raise RuntimeError("no INPUT_HOLD drives a signed or unsigned input in the generated VHDL")


def run_case(bambu, work, name):
    env = os.environ.copy()
    env.update(TMPDIR=str(work), TMP=str(work), TEMP=str(work))
    command = [
        str(bambu), str(SOURCES / f"{name}.cpp"), "--top-fname=hold_top",
        f"--generate-tb={SOURCES / f'tb_{name}.cpp'}", f"--benchmark-name={name}", "--clock-period=5",
        "--writer=H", "--simulate", f"--simulator={SIMULATOR}", f"--max-sim-cycles={MAX_CYCLES}",
    ]
    result = subprocess.run(command, cwd=work, env=env, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False)
    if result.returncode:
        raise RuntimeError(f"Bambu failed in {name} ({result.returncode}):\n{result.stdout}")
    check_input_holds(work)
    return f"PASS: {name}"


def main():
    jobs = resolve_parallelism(sys.argv[1:])
    bambu = os.environ.get("BAMBU") or shutil.which("bambu")
    if not bambu:
        raise SystemExit("bambu is required; set BAMBU or source the installed settings.sh")
    bambu = Path(bambu).resolve()
    SCRATCH.mkdir(parents=True, exist_ok=True)
    cases = [(name, lambda work, name=name: run_case(bambu, work, name)) for name in CASES]
    report_case_results(run_parallel_cases(cases, jobs, SCRATCH))


if __name__ == "__main__":
    main()
