#!/usr/bin/env python3
# Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
"""Check the remark of the ASTAnalyzer plugin on a loop of a pipelined function that keeps its own unroll request.

'#pragma HLS pipeline' on a function asks for the full unrolling of all its loops, but a loop with its own unroll
request (a factor, or no unrolling) keeps it, and bambu does not pipeline a function that still has a loop. A factor
that reaches the trip count of a for loop of constant bounds unrolls it fully, and gets no remark. With
-transform-remarks (bambu passes it at verbosity 4 or higher) the plugin says so on the lines marked REMARK, once each,
in C and in a C++ function template instantiated twice. Without the option it prints nothing, and the IR is the same.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

C_SOURCE = r'''
int pipelined(const int a[8])
{
#pragma HLS pipeline
   int s = 0;
#pragma HLS unroll factor=2
   for(int i = 0; i < 8; i++) /* REMARK */
      s += a[i];
#pragma HLS unroll off=true
   for(int i = 0; i < 8; i++) /* REMARK */
      s ^= a[i];
#pragma HLS unroll
   for(int i = 0; i < 8; i++)
      s -= a[i];
#pragma HLS unroll factor=8
   for(int i = 0; i < 8; i++)
      s += 2 * a[i];
#pragma HLS unroll factor=4
   for(int i = 0; i <= 3; i++)
      s += 3 * a[i];
   for(int i = 0; i < 8; i++)
      s += i;
   return s;
}

int not_pipelined(const int a[8])
{
   int s = 0;
#pragma HLS unroll factor=2
   for(int i = 0; i < 8; i++)
      s += a[i];
   return s;
}
'''

CXX_SOURCE = r'''
template <class T>
T pipelined(const T a[8])
{
#pragma HLS pipeline
   T s = 0;
#pragma HLS unroll factor=4
   for(int i = 0; i < 8; i++) // REMARK
      s += a[i];
   return s;
}
int use(const int a[8], const short b[8])
{
   return pipelined(a) + pipelined(b);
}
'''

REMARK = re.compile(r':(\d+):\d+: remark: function-pipeline: this loop keeps its own unroll request')


def remark_lines(source):
    return sorted(n for n, line in enumerate(source.split('\n'), 1) if 'REMARK' in line)


def loop_lines(found, expected):
    # The remark points at the pragma, on the line before the marked loop, or at the loop itself before clang 11,
    # where the attributes of a pragma have no location.
    return sorted(n + 1 if n + 1 in expected else n for n in found)


def compile_source(clang, plugin, work, path, language, remarks):
    plugin_arg = ['-Xclang', '-plugin-arg-ASTAnalyzer', '-Xclang']
    out = work / (path.name + ('.remarks' if remarks else '') + '.ll')
    cmd = [clang, '-fplugin=' + str(plugin.resolve()), '-Xclang', '-add-plugin', '-Xclang', 'ASTAnalyzer']
    cmd += plugin_arg + ['-action'] + plugin_arg + ['analyze'] + plugin_arg + ['-action'] + plugin_arg + ['optimize']
    cmd += plugin_arg + ['-outputdir'] + plugin_arg + [str(work)]
    if remarks:
        cmd += plugin_arg + ['-transform-remarks']
    cmd += language + ['-O2', '-Xclang', '-disable-llvm-passes', '-S', '-emit-llvm', str(path), '-o', str(out)]
    # Python 3.5 (the CI container): no capture_output/text arguments.
    result = subprocess.run(cmd, cwd=str(work), universal_newlines=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=dict(os.environ, TMPDIR=str(work)))
    return cmd, result, out


def check(clang, plugin, work, name, source, language):
    path = work / name
    path.write_text(source)
    failures = []
    cmd, with_remarks, ir_remarks = compile_source(clang, plugin, work, path, language, True)
    if with_remarks.returncode:
        return ['{}: exit code {}\n{}\n{}'.format(name, with_remarks.returncode, ' '.join(cmd), with_remarks.stderr)]
    expected = remark_lines(source)
    found = loop_lines((int(m.group(1)) for m in REMARK.finditer(with_remarks.stderr)), expected)
    if found != expected:
        failures.append('{}: remarks on lines {}, expected {}\n{}'.format(name, found, expected, with_remarks.stderr))
    cmd, without, ir_plain = compile_source(clang, plugin, work, path, language, False)
    if without.returncode:
        return failures + ['{}: exit code {}\n{}\n{}'.format(name, without.returncode, ' '.join(cmd), without.stderr)]
    if 'remark:' in without.stderr:
        failures.append('{}: remarks without -transform-remarks\n{}'.format(name, without.stderr))
    strip = lambda text: [line for line in text.split('\n') if not line.startswith('; ModuleID')]
    if strip(ir_remarks.read_text()) != strip(ir_plain.read_text()):
        failures.append('{}: -transform-remarks changes the IR'.format(name))
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--plugin', required=True, type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='pipeline-unroll-remark-') as tmp:
        work = Path(tmp)
        failures = check(args.clang, args.plugin, work, 'remark.c', C_SOURCE, ['-x', 'c'])
        failures += check(args.clang, args.plugin, work, 'remark.cpp', CXX_SOURCE, ['-x', 'c++', '-std=c++14'])
    if failures:
        print('\n'.join(failures))
        return 1
    print('pipeline unroll remark: passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
