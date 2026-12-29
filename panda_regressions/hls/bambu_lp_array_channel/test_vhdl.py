#!/usr/bin/env python3
# Copyright (C) 2026 Politecnico di Milano
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Simulate in VHDL designs that other suites check only in Verilog, because Verilator does not read VHDL.

- vhdl_wait_*: pipelined functions that wait for an operation of unbounded latency.
- vhdl_stall_*: loops that stall a pipelined function, in a pattern and while they wait. The function gets a stall
  input, which freezes the state and the stages of its controller.
- vhdl_input_hold: calls of a function pipelined with II>1, whose arguments go through INPUT_HOLD cells. VHDL does not
  allow a type conversion on the net that an output drives, so the net after an INPUT_HOLD must have the type of the
  cell output, a std_logic_vector, also when the unit input is signed or unsigned.
- vhdl_proxy_*: a function pipelined with II>1 that several callers share through proxies: a SELECTOR_HOLD cell keeps
  the selector of the proxy while the function reads its operands.
- vhdl_openmp_*: OpenMP designs, whose memory and synchronization components have inputs that nothing drives. VHDL does
  not allow to leave an input open.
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


HERE = Path(__file__).resolve().parent
TEST5 = HERE.parent / "bambu_specific_test5"
OPENMP = HERE.parent / "bambu_omp_predication"
SCRATCH = Path(tempfile.gettempdir())
SIMULATOR = os.environ.get("LP_VHDL_SIMULATOR", "MODELSIM")
# A pipeline that never leaves the wait keeps the simulation running: the limit is far above the cycles needed
MAX_CYCLES = 20000


def check_input_holds(rtl):
    """Without an INPUT_HOLD before an input that needs a conversion, the simulation would prove nothing."""
    driven = set(re.findall(r"\bout1\s*=>\s*(input_hold_\w+_out)\b", rtl))
    converted = set(re.findall(r"=>\s*(?:un)?signed\((input_hold_\w+_out)\)", rtl))
    if not driven & converted:
        raise RuntimeError("no INPUT_HOLD drives a signed or unsigned input in the generated VHDL")


def check_unconnected_input(port):
    """The design must keep an instance whose input vector port has no driver."""
    def check(rtl):
        if not re.search(rf'\b{port}\s*=>\s*"0+"', rtl):
            raise RuntimeError(f"no instance with an unconnected {port} in the generated VHDL")
    return check


def check_stall_input(rtl):
    """Without a stall input the loop has not stalled the function, and the simulation would prove nothing."""
    controller = re.search(r"\bentity\s+controller_fp_kernel\s+is\b.*?\bend\b", rtl, re.DOTALL | re.IGNORECASE)
    if not controller or not re.search(r"\bstall_port\s*:\s*in\b", controller.group(), re.IGNORECASE):
        raise RuntimeError("the controller of fp_kernel has no stall input in the generated VHDL")


def check_selector_holds(rtl):
    """Without a SELECTOR_HOLD the calls do not go through a proxy, and the simulation would prove nothing."""
    if not re.search(r"^\s*input_hold_\w+\s*:\s*(?:entity\s+\w+\.)?SELECTOR_HOLD\b", rtl, re.MULTILINE | re.IGNORECASE):
        raise RuntimeError("no SELECTOR_HOLD in the generated VHDL")


def proxy_case(*defines):
    return (["--top-fname=fp_top", str(TEST5 / "function_pipeline_phase.cpp"), "-DFP_PHASE_SHARED", *defines,
             "--enable-function-proxy", "--registered-inputs=no", "--clock-period=5",
             f"--generate-tb={TEST5 / 'tb_function_pipeline_phase.cpp'}"], [check_selector_holds])


def stall_case(define):
    return (["--top-fname=lp_sum", str(TEST5 / "loop_pipeline_pipelined_callee.cpp"), define, "--clock-period=5",
             f"--generate-tb={TEST5 / 'tb_loop_pipeline_callee.cpp'}"], [check_stall_input])


def wait_case(*defines):
    return (["--top-fname=fp_top", str(TEST5 / "function_pipeline_wait.cpp"), *defines, "--clock-period=5",
             f"--generate-tb={TEST5 / 'tb_function_pipeline_wait.cpp'}"], [])


def openmp_case(source, *unconnected):
    return (["--top-fname=omp_predication", str(OPENMP / f"{source}.cpp"), "-fopenmp", "-m64", "-DTHREADS=2",
             "--channels-type=MEM_ACC_NN", "--channels-number=2", "--memory-allocation-policy=NO_BRAM",
             f"--generate-tb={OPENMP / 'input.xml'}"], [check_unconnected_input(port) for port in unconnected])


# name: (arguments of bambu, checks of the generated VHDL)
CASES = {
    "vhdl_wait_one": wait_case("-DFP_WAIT_ONE", "-DFP_WAIT_II=1"),
    "vhdl_wait_one_stp": wait_case("-DFP_WAIT_ONE", "-DFP_WAIT_II=1", "-DFP_WAIT_STP"),
    "vhdl_wait_two": wait_case("-DFP_WAIT_TWO", "-DFP_WAIT_II=1"),
    "vhdl_wait_call": wait_case("-DFP_WAIT_CALL", "-DFP_WAIT_II=2"),
    "vhdl_wait_call_two": wait_case("-DFP_WAIT_CALL_TWO", "-DFP_WAIT_II=4", "-DFP_WAIT_CALLEE_II=3"),
    "vhdl_stall_pattern": stall_case("-DLP_CALLEE_II4"),
    "vhdl_stall_wait": stall_case("-DLP_CALLEE_WAIT_II4"),
    "vhdl_input_hold": (["--top-fname=hold_top", str(HERE / "vhdl_input_hold.cpp"), "--clock-period=5",
                         f"--generate-tb={HERE / 'tb_vhdl_input_hold.cpp'}"], [check_input_holds]),
    "vhdl_proxy_loop": proxy_case("-DFP_PHASE_LOOP=3"),
    "vhdl_proxy_straight_line": proxy_case("-DFP_PHASE_STRAIGHT", "-DFP_PHASE_DEPTH=2"),
    "vhdl_openmp_fork": openmp_case("fork", "M_tag", "kmp_bambu_barrier_reached_we"),
    "vhdl_openmp_critical": openmp_case("critical", "M_tag", "kmp_lock_acquired_tag"),
}


def run_case(bambu, work, name, arguments, checks):
    env = os.environ.copy()
    env.update(TMPDIR=str(work), TMP=str(work), TEMP=str(work))
    command = [
        str(bambu), *arguments, f"--benchmark-name={name}", "--writer=H", "--simulate", f"--simulator={SIMULATOR}",
        f"--max-sim-cycles={MAX_CYCLES}",
    ]
    result = subprocess.run(command, cwd=work, env=env, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False)
    if result.returncode:
        raise RuntimeError(f"Bambu failed in {name} ({result.returncode}):\n{result.stdout}")
    rtl = "\n".join(path.read_text(encoding="utf-8", errors="replace") for path in work.rglob("*.vhd"))
    for check in checks:
        check(rtl)
    return f"PASS: {name}"


def main():
    jobs = resolve_parallelism(sys.argv[1:])
    bambu = os.environ.get("BAMBU") or shutil.which("bambu")
    if not bambu:
        raise SystemExit("bambu is required; set BAMBU or source the installed settings.sh")
    bambu = Path(bambu).resolve()
    SCRATCH.mkdir(parents=True, exist_ok=True)
    cases = [(name, lambda work, name=name, case=case: run_case(bambu, work, name, *case))
             for name, case in CASES.items()]
    report_case_results(run_parallel_cases(cases, jobs, SCRATCH))


if __name__ == "__main__":
    main()
