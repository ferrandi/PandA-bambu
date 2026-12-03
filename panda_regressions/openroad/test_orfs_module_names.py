#!/usr/bin/env python3
"""Check how the OpenROAD backend passes SYNTH_KEEP/RETIME_MODULES to ORFS.

launch.sh resolves logical module names (mul_node_FU, plain, ...) against the
canonicalized RTLIL and hands ORFS a Tcl list of the elaborated names. Older
ORFS revisions select each entry as an exact RTLIL name; the pinned revision
matches each entry as a glob against 'select -list-mod *', which prints public
identifiers without their leading '\\'.

The first part always runs: it calls the resolver of launch.sh on a fixture and,
when tclsh is available, parses its output as synth.tcl does. The second part
runs the ORFS synthesis of a small design in a Docker image and checks that an
ordinary and a parameterized module are both kept and retimed; it runs only
with --orfs-image, and is skipped when Docker or the image is missing.
"""

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
LAUNCH = ROOT / "etc/libtech/backend/openroad/flow/launch.sh"
SKIP = 77

HASH_MUL = "$paramod$028b0ac4fa6d75a8694dc19b3601daeb0fbcd600\\ui_mul_node_FU"
SHORT_PARAM = "$paramod\\paramed\\W=s32'00000000000000000000000000001000"
FIXTURE_RTLIL = f"""module \\plain
end
module {SHORT_PARAM}
end
module {HASH_MUL}
end
module \\top
end
"""

DESIGN_V = """\
module plain(input clk, input [15:0] a, b, output reg [31:0] y);
   reg [31:0] p0, p1;
   always @(posedge clk) begin p0 <= a * b; p1 <= p0; y <= p1; end
endmodule
module paramed #(parameter W = 8)(input clk, input [W-1:0] a, b, output reg [2*W-1:0] y);
   reg [2*W-1:0] p0, p1;
   always @(posedge clk) begin p0 <= a * b; p1 <= p0; y <= p1; end
endmodule
module top(input clk, input [15:0] a, b, output [31:0] y1, y2);
   plain u1(.clk(clk), .a(a), .b(b), .y(y1));
   paramed #(.W(16)) u2(.clk(clk), .a(a), .b(b), .y(y2));
endmodule
"""

failures = []


def check(cond, msg):
    print(("PASS " if cond else "FAIL ") + msg)
    if not cond:
        failures.append(msg)


def resolver_function():
    text = LAUNCH.read_text(encoding="utf-8")
    m = re.search(r"^resolve_orfs_module_names\(\)\n\{\n.*?^\}\n", text, re.S | re.M)
    if not m:
        sys.exit(f"resolve_orfs_module_names() not found in {LAUNCH}")
    return m.group(0)


def resolve(rtlil, optional, required, glob_literal):
    script = resolver_function() + '\nresolve_orfs_module_names "$@"\n'
    out = subprocess.run(["bash", "-c", script, "resolve", str(rtlil), optional, required, optional, required,
                          "1" if glob_literal else "0"], check=True, capture_output=True, text=True).stdout
    keep, retime = out.split("\0")
    return keep, retime


def tcl_eval(script):
    return subprocess.run(["tclsh"], input=script, check=True, capture_output=True, text=True).stdout


def tcl_quote(s):
    return "{" + s + "}" if not re.search(r"[{}\\]", s) else '"' + re.sub(r'([\\"$\[\]{}])', r"\\\1", s) + '"'


def listed_name(rtlil_name):
    # 'select -list-mod *' prints public identifiers without the leading '\'
    return rtlil_name[1:] if rtlil_name.startswith("\\") else rtlil_name


def unit_tests(tmp):
    rtlil = tmp / "fixture.rtlil"
    rtlil.write_text(FIXTURE_RTLIL, encoding="utf-8")
    optional = "mul_node_FU ui_mul_node_FU"
    required = "plain paramed"
    expected = [HASH_MUL, "\\plain", SHORT_PARAM]

    keep_old, retime_old = resolve(rtlil, optional, required, glob_literal=False)
    keep_new, retime_new = resolve(rtlil, optional, required, glob_literal=True)
    check(keep_old == retime_old and keep_new == retime_new, "keep and retime lists agree")

    if not shutil.which("tclsh"):
        print("SKIP Tcl list checks: tclsh not found")
        return
    env_var = "ORFS_TEST_MODULES"
    modules = " ".join(tcl_quote(listed_name(n)) for n in ["\\plain", SHORT_PARAM, HASH_MUL, "\\top"])

    # Older ORFS: 'select -module $module' needs the exact RTLIL name.
    os.environ[env_var] = keep_old
    got = tcl_eval(f'foreach m $::env({env_var}) {{ puts $m }}\n').splitlines()
    check(got == expected, f"legacy entries are the exact RTLIL names: {got}")

    # Pinned ORFS: each entry must glob-match exactly its own listed module.
    os.environ[env_var] = keep_new
    got = tcl_eval(f"""set modules [list {modules}]
foreach pattern $::env({env_var}) {{ puts [join [lsearch -all -inline -glob $modules $pattern] "|"] }}
""").splitlines()
    check(got == [listed_name(n) for n in expected],
          f"native entries each match exactly one listed module: {got}")


def integration_test(tmp, image, platform):
    if not shutil.which("docker"):
        print("SKIP ORFS synthesis: docker not found")
        return False
    if subprocess.run(["docker", "image", "inspect", image], capture_output=True).returncode != 0:
        print(f"SKIP ORFS synthesis: image {image} not present locally")
        return False
    synth_tcl = subprocess.run(["docker", "run", "--rm", image, "cat", "/OpenROAD-flow-scripts/flow/scripts/synth.tcl"],
                               capture_output=True, text=True).stdout
    if "lsearch -glob $modules $pattern" not in synth_tcl:
        # launch.sh takes its legacy path (exact names, custom retime script) there
        print(f"SKIP ORFS synthesis: {image} has no native SYNTH_RETIME_MODULES list handling")
        return False
    work = tmp / "orfs"
    work.mkdir()
    (work / "design.v").write_text(DESIGN_V, encoding="utf-8")
    (work / "design.sdc").write_text("create_clock [get_ports clk] -period 2\n", encoding="utf-8")
    (work / "config.mk").write_text(f"""export PLATFORM = {platform}
export DESIGN_NAME = top
export VERILOG_FILES = /work/design.v
export SDC_FILE = /work/design.sdc
export CORE_UTILIZATION = 10
""", encoding="utf-8")

    def make(target, extra_env):
        cmd = ["docker", "run", "--rm", "-u", f"{os.getuid()}:{os.getgid()}", "-v", f"{work}:/work",
               "-w", "/OpenROAD-flow-scripts/flow", "-e", "WORK_HOME=/work", "-e", "DESIGN_CONFIG=/work/config.mk"]
        for k, v in extra_env.items():
            cmd += ["-e", f"{k}={v}"]
        cmd += [image, "bash", "-lc", f". ../env.sh; make -f /OpenROAD-flow-scripts/flow/Makefile {target}"]
        return subprocess.run(cmd, capture_output=True, text=True)

    base = f"/work/results/{platform}/top/base"
    r = make(f"{base}/1_1_yosys_canonicalize.rtlil", {})
    check(r.returncode == 0, "ORFS canonicalization runs")
    if r.returncode != 0:
        print(r.stdout[-2000:], r.stderr[-2000:])
        return True
    rtlil = work / f"results/{platform}/top/base/1_1_yosys_canonicalize.rtlil"
    keep, retime = resolve(rtlil, "", "plain paramed", glob_literal=True)
    r = make("synth", {"SYNTH_KEEP_MODULES": keep, "SYNTH_RETIME_MODULES": retime})
    check(r.returncode == 0, f"ORFS synthesis accepts SYNTH_KEEP/RETIME_MODULES={keep}")
    if r.returncode != 0:
        print(r.stdout[-3000:], r.stderr[-2000:])
        return True
    log = (work / f"logs/{platform}/top/base/1_2_yosys.log").read_text(errors="replace")
    netlist = (work / f"results/{platform}/top/base/1_2_yosys.v").read_text(errors="replace")
    retime_passes = retime_abc_passes(log)
    # The Verilog netlist writes 'plain' and '\$paramod\paramed\...', the log '\plain' and '$paramod\paramed\...'.
    for name, in_netlist, in_log in (("plain", r"plain\b", r"\\plain'"),
                                     ("paramed", r"\\\$paramod\\paramed\\", r"\$paramod\\paramed\\")):
        check(re.search(rf"^module {in_netlist}", netlist, re.M) is not None, f"{name} is kept as a module")
        check(any(re.search(rf"`{in_log}", p) for p in retime_passes), f"{name} goes through the retiming abc pass")

    # Control: without SYNTH_RETIME_MODULES no abc pass leaves the top out.
    for sub in ("logs", "results", "reports", "objects"):
        shutil.rmtree(work / sub / platform / "top" / "base" if sub != "objects" else work / sub, ignore_errors=True)
    r = make("synth", {"SYNTH_KEEP_MODULES": keep})
    check(r.returncode == 0, "ORFS synthesis runs with SYNTH_KEEP_MODULES only")
    if r.returncode == 0:
        log = (work / f"logs/{platform}/top/base/1_2_yosys.log").read_text(errors="replace")
        check(not retime_abc_passes(log), "without SYNTH_RETIME_MODULES there is no retiming abc pass")
    return True


def retime_abc_passes(log):
    # The retiming abc runs on the selected modules only; the final mapping
    # pass also extracts the top module.
    passes = re.split(r"^\d+\. Executing ABC pass", log, flags=re.M)[1:]
    return [p.split("\nEnd of script", 1)[0] for p in passes
            if "Extracting gate netlist of module `\\top'" not in re.split(r"^\d+\. Executing ", p, flags=re.M)[0]]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--orfs-image", default=os.environ.get("PANDA_TEST_ORFS_IMAGE", ""),
                        help="ORFS Docker image for the synthesis check (default: skip it)")
    parser.add_argument("--platform", default="nangate45")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="orfs_module_names_") as d:
        tmp = pathlib.Path(d)
        unit_tests(tmp)
        if args.orfs_image:
            integration_test(tmp, args.orfs_image, args.platform)
        else:
            print("SKIP ORFS synthesis: pass --orfs-image (or set PANDA_TEST_ORFS_IMAGE) to run it")
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
