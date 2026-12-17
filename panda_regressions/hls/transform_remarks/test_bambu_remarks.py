#!/usr/bin/env python3
# Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
"""Check what bambu prints about the transformations it could not apply, by verbosity.

remarks.c has a case for each kind of message. At -v4 bambu passes -panda-transform-remarks and -transform-remarks to
the compiler plugins and prints the compiler output: every remark below must appear, each line once, and the
scheduler explains the loops it does not pipeline. At -v3 the compiler output is printed too, once (it used to be
printed twice, while the compiler ran and again afterwards), and without remarks. At the default verbosity there are
no remarks.

The test runs the bambu of the installation of this build (cmake --install): it exits with 77, a skip, when there is
none.
"""
import argparse
import collections
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent

# Substrings of lines that -v4 must print, once each.
EXPECTED_V4 = [
    "remark: function-pipeline: this loop keeps its own unroll request (a factor of 2), while the pipelining of "
    "'pipelined' unrolls all its other loops fully; the function keeps a loop",
    "remark: array-partition: in function 'top': the index of an access to a local object of type [8 x i32] can "
    "select any of its 8 banks at run time, so the access is built for all of them; the index depends only on loop "
    "counters and constants: unrolling those loops fully may make it a constant",
    "remark: static-field-split: in function 'top': static 's' is not split into one object per field: a record in "
    "it is read or written as a whole",
    "remark: static-field-split: in function 'top': static 't' is not split into one object per field: a record in "
    "it is read or written as a whole",
    "remark: static-state-promotion: in function 'top': static 'top.hist' is written in a loop and stays in memory: "
    "it is accessed at an offset",
    "not considered for loop pipelining: it contains other loops",
    "not pipelined: its minimum initiation interval minII=",
]
# Ends of lines that -v4 must print, once each: buf[(i + x) & 7] keeps x once unrolled, and gets no advice.
EXPECTED_V4_ENDS = [
    "remark: array-partition: in function 'top': the index of an access to a local object of type [8 x i32] can "
    "select any of its 8 banks at run time, so the access is built for all of them",
]
WARNING_MARKER = 'warning: "transform-remarks-test: compiler output marker"'


def bambu_environment(bambu):
    """The environment of the installation of bambu: its settings.sh sourced (as test_frontend_std.py does)."""
    env = dict(os.environ)
    for candidate in (bambu.parent.parent, bambu.parent):
        settings = candidate / "settings.sh"
        if not settings.is_file():
            continue
        # Python 3.5 (the CI container): no capture_output/text arguments.
        dump = subprocess.run(["bash", "-c", 'source "$1" >/dev/null 2>&1 && env -0', "remarks", str(settings)],
                              universal_newlines=True, stdout=subprocess.PIPE, check=True).stdout
        for entry in dump.split("\0"):
            key, sep, value = entry.partition("=")
            if sep and key:
                env[key] = value
        if env.get("BAMBU_HLS") and env.get("BAMBU_HLS_BACKEND_PATH"):
            return env
    raise SystemExit("cannot initialize the bambu environment for {}: no settings.sh found".format(bambu))


def run_bambu(bambu, env, work, name, compiler, verbosity):
    out_dir = work / name
    out_dir.mkdir()
    cmd = [str(bambu), str(HERE / "remarks.c"), "--top-fname=top", "--compiler=" + compiler] + verbosity
    result = subprocess.run(cmd, cwd=str(out_dir), universal_newlines=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, env=dict(env, TMPDIR=str(work)))
    return cmd, result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bambu", required=True, type=Path)
    parser.add_argument("--compiler", default="I386_CLANG16")
    args = parser.parse_args()
    if not args.bambu.exists():
        print("skipped: {} does not exist (run cmake --install first)".format(args.bambu))
        return 77

    env = bambu_environment(args.bambu)
    failures = []
    with tempfile.TemporaryDirectory(prefix="bambu-remarks-") as tmp:
        work = Path(tmp)
        runs = {}
        for name, verbosity in (("v4", ["-v4"]), ("v3", ["-v3"]), ("default", [])):
            cmd, result = run_bambu(args.bambu, env, work, name, args.compiler, verbosity)
            if result.returncode:
                failures.append("{}: exit code {}\n{}\n{}".format(name, result.returncode, " ".join(cmd),
                                                                  result.stdout[-4000:]))
            runs[name] = result.stdout.split("\n")

        v4 = runs["v4"]
        for text in EXPECTED_V4:
            count = sum(1 for line in v4 if text in line)
            if count != 1:
                failures.append("-v4: {} lines with: {}".format(count, text))
        for text in EXPECTED_V4_ENDS:
            count = sum(1 for line in v4 if line.rstrip().endswith(text))
            if count != 1:
                failures.append("-v4: {} lines ending with: {}".format(count, text))
        repeated = [line for line, n in collections.Counter(l for l in v4 if "remark:" in l).items() if n > 1]
        if repeated:
            failures.append("-v4: remarks printed more than once:\n" + "\n".join(repeated))
        for name in ("v4", "v3"):
            count = sum(1 for line in runs[name] if WARNING_MARKER in line)
            if count != 1:
                failures.append("{}: the compiler output is printed {} times, not once".format(name, count))
        for name in ("v3", "default"):
            remarks = [line for line in runs[name] if "remark:" in line]
            if remarks:
                failures.append("{}: remarks below -v4:\n{}".format(name, "\n".join(remarks)))
    if failures:
        print("\n".join(failures))
        return 1
    print("bambu transformation remarks: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
