#!/usr/bin/env python3
# Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
"""Check that a function-level HLS pragma written in a function template applies to every instantiation.

The ASTAnalyzer plugin stores the function-level pragmas (dataflow, pipeline, interface, cache, bus, inline) as
attributes of each function in architecture.xml. The pragma of a function template belongs to the template: every
instantiation must get it, not only the first one analyzed. The source below is compiled with the plugin and the
attributes of each instantiation are read back from architecture.xml.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

SOURCE = r'''
void a(int* x)
{
   *x += 1;
}
void b(int* x)
{
   *x *= 2;
}

// Two implicit instantiations and an explicit one.
template <int N>
void f(int* x)
{
#pragma HLS dataflow
   a(x);
   b(x + N);
}
template void f<7>(int*);

// Other kinds of pragma, one of them written before the template header.
#pragma HLS cache bundle=gmem line_count=4 line_size=8
template <class T>
T g(T* x)
{
#pragma HLS interface port=x mode=m_axi offset=direct bundle=gmem
#pragma HLS pipeline II=2
   return *x + 1;
}

// Inline and bus pragmas.
template <int N>
int not_inlined(int x)
{
#pragma HLS inline off
   return x * N;
}

template <int N>
int inlined(int x)
{
#pragma HLS inline
   return x + N;
}

template <int N>
void banked(int* x)
{
#pragma HLS bus mode=minimal bank_number=2
   a(x + N);
}

namespace ns
{
   // h<2> is instantiated, and reaches the analyzer, before the namespace is closed and h itself is analyzed: its
   // return type is needed by early.
   template <int N>
   auto h(int* x)
   {
#pragma HLS dataflow
      a(x);
      b(x + N);
      return N;
   }

   int early(int* x)
   {
      return h<2>(x);
   }

   // Analyzed when the namespace is closed, after the member functions defined in S: they must not take its pragma.
   template <int N>
   void kernel(int* x)
   {
#pragma HLS pipeline II=4
      a(x + N);
   }

   template <int N>
   struct S
   {
      void run(int* x)
      {
#pragma HLS dataflow
         kernel<N>(x);
         b(x);
      }

      void out_of_line(int* x);

      template <int M>
      int member_template(int x)
      {
#pragma HLS pipeline II=3
         return x + M + N;
      }
   };

   template <int N>
   void S<N>::out_of_line(int* x)
   {
#pragma HLS dataflow
      a(x);
      b(x + N);
   }
} // namespace ns

// A function after the templates: it must not take any of their pragmas.
int top(int* x)
{
   f<3>(x);
   f<5>(x);
   long y = *x;
   int r = g(x) + static_cast<int>(g(&y));
   r += ns::h<4>(x);
   ns::S<1> s1;
   ns::S<2> s2;
   s1.run(x);
   s2.run(x);
   s1.out_of_line(x);
   s2.out_of_line(x);
   r += s1.member_template<1>(r) + s1.member_template<2>(r) + s2.member_template<1>(r);
   r += not_inlined<1>(r) + not_inlined<2>(r) + inlined<1>(r) + inlined<2>(r);
   banked<1>(x);
   banked<2>(x);
   return r + ns::early(x);
}
'''

# symbol -> {attribute: value} expected on the <function> element of architecture.xml. None as a value: the attribute
# must be missing.
NO_PRAGMA = {'dataflow_top': None, 'pipeline_ii': None, 'pipeline_style': None}
DATAFLOW = {'dataflow_top': '1', 'pipeline_ii': None}
EXPECTED = {
    '_Z1fILi3EEvPi': DATAFLOW,
    '_Z1fILi5EEvPi': DATAFLOW,
    '_Z1fILi7EEvPi': DATAFLOW,
    '_Z1gIiET_PS0_': {'pipeline_ii': '2', 'pipeline_style': 'frp', 'dataflow_top': None},
    '_Z1gIlET_PS0_': {'pipeline_ii': '2', 'pipeline_style': 'frp', 'dataflow_top': None},
    '_ZN2ns1hILi2EEEDaPi': DATAFLOW,
    '_ZN2ns1hILi4EEEDaPi': DATAFLOW,
    '_ZN2ns6kernelILi1EEEvPi': {'pipeline_ii': '4', 'dataflow_top': None},
    '_ZN2ns6kernelILi2EEEvPi': {'pipeline_ii': '4', 'dataflow_top': None},
    '_ZN2ns1SILi1EE3runEPi': DATAFLOW,
    '_ZN2ns1SILi2EE3runEPi': DATAFLOW,
    '_ZN2ns1SILi1EE11out_of_lineEPi': DATAFLOW,
    '_ZN2ns1SILi2EE11out_of_lineEPi': DATAFLOW,
    '_ZN2ns1SILi1EE15member_templateILi1EEEii': {'pipeline_ii': '3', 'dataflow_top': None},
    '_ZN2ns1SILi1EE15member_templateILi2EEEii': {'pipeline_ii': '3', 'dataflow_top': None},
    '_ZN2ns1SILi2EE15member_templateILi1EEEii': {'pipeline_ii': '3', 'dataflow_top': None},
    '_Z11not_inlinedILi1EEii': {'inline': 'off'},
    '_Z11not_inlinedILi2EEii': {'inline': 'off'},
    '_Z7inlinedILi1EEii': {'inline': 'self'},
    '_Z7inlinedILi2EEii': {'inline': 'self'},
    '_Z6bankedILi1EEvPi': {'dataflow_top': None},
    '_Z6bankedILi2EEvPi': {'dataflow_top': None},
    '_Z3topPi': NO_PRAGMA,
    '_ZN2ns5earlyEPi': NO_PRAGMA,
}

# symbol -> {bundle name: {attribute: value}} expected in the <bundles> of the function.
GMEM = {'gmem': {'mode': 'm_axi', 'cache_line_count': '4', 'cache_line_size': '8'}}
EXPECTED_BUNDLES = {
    '_Z1gIiET_PS0_': GMEM,
    '_Z1gIlET_PS0_': GMEM,
    '_Z6bankedILi1EEvPi': {'bus': {'mode': 'minimal', 'bank_number': '2'}},
    '_Z6bankedILi2EEvPi': {'bus': {'mode': 'minimal', 'bank_number': '2'}},
}

# A wrong pragma in a template instantiated twice: the error is reported once, not once per instantiation.
ERROR_SOURCE = r'''
void a(int* x)
{
   *x += 1;
}

template <int N>
void f(int* x)
{
#pragma HLS dataflow unexpected
   a(x + N);
}

void top(int* x)
{
   f<3>(x);
   f<5>(x);
}
'''


def compile_with_plugin(clang, plugin, work, source, out_ir):
    plugin_arg = ['-Xclang', '-plugin-arg-ASTAnalyzer', '-Xclang']
    cmd = [clang, '-fplugin=' + str(plugin.resolve()), '-Xclang', '-add-plugin', '-Xclang', 'ASTAnalyzer']
    cmd += plugin_arg + ['-action'] + plugin_arg + ['analyze'] + plugin_arg + ['-action'] + plugin_arg + ['optimize']
    cmd += plugin_arg + ['-outputdir'] + plugin_arg + [str(work)]
    cmd += ['-x', 'c++', '-std=c++14', '-O2', '-Xclang', '-disable-llvm-passes', '-S', '-emit-llvm', str(source),
            '-o', str(out_ir)]
    # Python 3.5 (the CI container): no capture_output/text arguments.
    result = subprocess.run(cmd, cwd=str(work), universal_newlines=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=dict(os.environ, TMPDIR=str(work)))
    return cmd, result


def check_attributes(arch_path):
    """Return the failures of the attributes read from architecture.xml."""
    functions = {f.get('symbol'): f for f in ET.parse(str(arch_path)).getroot().iter('function')}
    failures = []
    for symbol, expected in sorted(EXPECTED.items()):
        function = functions.get(symbol)
        if function is None:
            failures.append('{}: missing in architecture.xml'.format(symbol))
            continue
        for attribute, value in sorted(expected.items()):
            if function.get(attribute) != value:
                failures.append('{}: {}={!r}, expected {!r}'.format(symbol, attribute, function.get(attribute), value))
    for symbol, bundles in sorted(EXPECTED_BUNDLES.items()):
        function = functions.get(symbol)
        if function is None:
            continue
        found = {b.get('name'): b for b in function.iter('bundle')}
        for name, attributes in sorted(bundles.items()):
            if name not in found:
                failures.append('{}: no bundle {}'.format(symbol, name))
                continue
            for attribute, value in sorted(attributes.items()):
                if found[name].get(attribute) != value:
                    failures.append('{}: bundle {} {}={!r}, expected {!r}'.format(symbol, name, attribute,
                                                                                found[name].get(attribute), value))
    return failures


def check_error_reported_once(clang, plugin, tmp):
    """Return the failures of the wrong pragma in a template instantiated twice."""
    work = Path(tmp) / 'error'
    work.mkdir()
    source = work / 'error.cpp'
    source.write_text(ERROR_SOURCE)
    cmd, result = compile_with_plugin(clang, plugin, work, source, work / 'error.ll')
    count = result.stderr.count('error: Unexpected attribute')
    if not result.returncode or count != 1:
        return ['wrong pragma in a template: exit code {}, "Unexpected attribute" reported {} times, expected once\n'
                '{}\n{}'.format(result.returncode, count, ' '.join(cmd), result.stderr)]
    return []


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--plugin', required=True, type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='template-function-pragmas-') as tmp:
        work = Path(tmp) / 'main'
        work.mkdir()
        source = work / 'template_pragmas.cpp'
        source.write_text(SOURCE)
        cmd, result = compile_with_plugin(args.clang, args.plugin, work, source, work / 'template_pragmas.ll')
        if result.returncode:
            print(' '.join(cmd))
            print(result.stderr)
            return 1
        arch_path = work / 'architecture.xml'
        failures = check_attributes(arch_path)
        if failures:
            print('\n'.join(failures))
            print(arch_path.read_text())
            return 1
        failures = check_error_reported_once(args.clang, args.plugin, tmp)
        if failures:
            print('\n'.join(failures))
            return 1
    print('template function pragmas: passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
