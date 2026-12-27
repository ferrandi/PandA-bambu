#!/usr/bin/env python3
# Copyright (C) 2026 Politecnico di Milano
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Simulate in VHDL the pipelined functions that wait for an operation of unbounded latency.

bambu_specific_test5 checks the same sources in Verilog: its CI job has only Verilator, which does not read VHDL.
"""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from test_global_pipeline_stall import report_case_results, run_parallel_cases
from test_timed_capture import resolve_parallelism


SOURCES = Path(__file__).resolve().parents[1] / "bambu_specific_test5"
SCRATCH = Path(tempfile.gettempdir())
SIMULATOR = os.environ.get("LP_VHDL_SIMULATOR", "MODELSIM")
# A pipeline that never leaves the wait keeps the simulation running: the limit is far above the cycles needed
MAX_CYCLES = 20000
CASES = {
    "vhdl_wait_one": ["-DFP_WAIT_ONE", "-DFP_WAIT_II=1"],
    "vhdl_wait_one_stp": ["-DFP_WAIT_ONE", "-DFP_WAIT_II=1", "-DFP_WAIT_STP"],
    "vhdl_wait_two": ["-DFP_WAIT_TWO", "-DFP_WAIT_II=1"],
    "vhdl_wait_call": ["-DFP_WAIT_CALL", "-DFP_WAIT_II=2"],
}


def run_case(bambu, work, name, defines):
    env = os.environ.copy()
    env.update(TMPDIR=str(work), TMP=str(work), TEMP=str(work))
    command = [
        str(bambu), str(SOURCES / "function_pipeline_wait.cpp"), "--top-fname=fp_top", *defines,
        f"--generate-tb={SOURCES / 'tb_function_pipeline_wait.cpp'}", f"--benchmark-name={name}", "--clock-period=5",
        "--writer=H", "--simulate", f"--simulator={SIMULATOR}", f"--max-sim-cycles={MAX_CYCLES}",
    ]
    result = subprocess.run(command, cwd=work, env=env, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False)
    if result.returncode:
        raise RuntimeError(f"Bambu failed in {name} ({result.returncode}):\n{result.stdout}")
    return f"PASS: {name}"


def main():
    jobs = resolve_parallelism(sys.argv[1:])
    bambu = os.environ.get("BAMBU") or shutil.which("bambu")
    if not bambu:
        raise SystemExit("bambu is required; set BAMBU or source the installed settings.sh")
    bambu = Path(bambu).resolve()
    SCRATCH.mkdir(parents=True, exist_ok=True)
    cases = [(name, lambda work, name=name, defines=defines: run_case(bambu, work, name, defines))
             for name, defines in CASES.items()]
    report_case_results(run_parallel_cases(cases, jobs, SCRATCH))


if __name__ == "__main__":
    main()
