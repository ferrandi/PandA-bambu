#!/usr/bin/env python3
# Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
"""Check that a function-scope '#pragma HLS pipeline' asks for the full unrolling of the loops of the function.

The ASTAnalyzer plugin gives each loop of a function pipelined as a whole the hint of
'#pragma clang loop unroll(full)'. The source below is compiled with the plugin, without running any LLVM pass, and
the unroll requests found on the loops of every function are compared with the expected ones.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

SOURCE = r'''
// Nested loops and a while loop: three full unroll requests.
int pipelined(int x)
{
#pragma HLS pipeline
   int acc = 0;
   for(int i = 0; i < 2; ++i)
   {
      for(int j = 0; j < 4; ++j)
      {
         acc += x * j;
      }
   }
   int k = 0;
   while(k < 3)
   {
      acc ^= k;
      ++k;
   }
   return acc;
}

// No pragma: the loop is left alone.
int plain(int x)
{
   int s = 0;
   for(int k = 0; k < 4; ++k)
   {
      s += x;
   }
   return s;
}

// Pipelining switched off: the loop is left alone.
int pipelined_off(int x)
{
#pragma HLS pipeline off
   int s = 0;
   for(int k = 0; k < 4; ++k)
   {
      s += x;
   }
   return s;
}

// A loop that already carries an unroll request keeps it, the labelled one gets the full unroll request.
int keep_user(int x)
{
#pragma HLS pipeline II=2
   int s = 0;
#pragma clang loop unroll(disable)
   for(int k = 0; k < 4; ++k)
   {
      s += x;
   }
Second:
   for(int k = 0; k < 3; ++k)
   {
      s *= x;
   }
   return s;
}

// The pragma of a template is applied to every instantiation (hls4ml kernels are templates).
template <int N>
int tmpl(int x)
{
#pragma HLS pipeline
   int s = 0;
   for(int k = 0; k < N; ++k)
   {
      s += x;
   }
   return s;
}

// Defined after the template: its loop must not be taken for one of the template.
int after_tmpl(int x)
{
   int s = tmpl<3>(x) + tmpl<5>(x);
   for(int k = 0; k < 4; ++k)
   {
      s -= x;
   }
   return s;
}

// The hls4ml layout: a kernel template, then a class template whose member function, defined in the class, calls it.
// The member function reaches the analyzer before the kernel and must not take the pragma of the kernel.
namespace ns
{
   template <int N>
   int kernel(int x)
   {
#pragma HLS pipeline
      int s = 0;
      for(int k = 0; k < N; ++k)
      {
         s += x * k;
      }
      return s;
   }

   template <int N>
   struct Wrapper
   {
      static int run(int x)
      {
#pragma HLS inline
         return kernel<N>(x);
      }
   };
} // namespace ns

int use_wrapper(int x)
{
   return ns::Wrapper<4>::run(x);
}
'''

# mangled function name -> (number of loops with llvm.loop.unroll.full, number with llvm.loop.unroll.disable)
EXPECTED = {
    '_Z9pipelinedi': (3, 0),
    '_Z5plaini': (0, 0),
    '_Z13pipelined_offi': (0, 0),
    '_Z9keep_useri': (1, 1),
    '_Z4tmplILi3EEii': (1, 0),
    '_Z4tmplILi5EEii': (1, 0),
    '_Z10after_tmpli': (0, 0),
    '_ZN2ns6kernelILi4EEEii': (1, 0),
}


def loop_requests(ir):
    """Return {function: [unroll requests of each loop ID]} for the functions defined in ir."""
    metadata = dict(re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}$', ir, re.M))

    def strings(node, seen):
        if node in seen or node not in metadata:
            return []
        seen.add(node)
        found = re.findall(r'!"([^"]+)"', metadata[node])
        for ref in re.findall(r'!(\d+)', metadata[node]):
            found += strings(ref, seen)
        return found

    result = {}
    for name, body in re.findall(r'^define [^@]*@"?([\w.$]+)"?\(.*?\{\n(.*?)^\}', ir, re.M | re.S):
        ids = sorted(set(re.findall(r'!llvm\.loop !(\d+)', body)))
        result[name] = [[s for s in strings(i, set()) if s.startswith('llvm.loop.unroll.')] for i in ids]
    return result


# II values of '#pragma HLS pipeline II=<value>': (value, initiation interval stored in architecture.xml or None when
# the pragma must be rejected). The interval is read back as an unsigned, so values above 2^32-1 are errors.
II_CASES = [
    ('2', '2'),
    ('007', '7'),
    ('4294967295', '4294967295'),
    ('0', None),
    ('4294967296', None),
    ('99999999999999999999', None),
    ('2x', None),
]


# Cases compiled one by one, as C++14. Each case:
# (name, source, pipelined symbols, {function: number of loops with llvm.loop.unroll.full}, warning expected
#  [, patterns that architecture.xml must contain]).
# A pipeline pragma written before a declaration without a body: the declaration leaves it pending, the definition of the
# same function takes it, and with no definition it is reported as not associated.
_LOOP = '   int s = 0;\n   for(int k = 0; k < 4; ++k)\n   {\n      s += x;\n   }\n'
FORWARD_CASES = [
    ('template',
     '#pragma HLS pipeline\ntemplate <class T>\nT f(T x);\n\ntemplate <class T>\nT f(T x)\n{\n' +
     _LOOP.replace('int s', 'T s') + '   return s;\n}\n\nint use(int x)\n{\n   return f(x);\n}\n',
     ['_Z1fIiET_S0_'], {'_Z1fIiET_S0_': 1, '_Z3usei': 0}, False),
    ('plain',
     '#pragma HLS pipeline\nint g(int x);\n\nint g(int x)\n{\n' + _LOOP + '   return s;\n}\n',
     ['_Z1gi'], {'_Z1gi': 1}, False),
    ('other_definition_first',
     '#pragma HLS pipeline\nint h(int x);\n\nint other(int x)\n{\n' + _LOOP + '   return s + h(x);\n}\n\n'
     'int h(int x)\n{\n' + _LOOP + '   return s;\n}\n',
     ['_Z1hi'], {'_Z1hi': 1, '_Z5otheri': 0}, False),
    ('no_definition',
     '#pragma HLS pipeline\nint h(int x);\n\nint user(int x)\n{\n' + _LOOP + '   return s + h(x);\n}\n',
     [], {'_Z4useri': 0}, True),
]
# A function template in a namespace reaches the plugin when the namespace is closed, but a deduced return type or a
# constant evaluation instantiates it before: the first instantiation must not keep the pragma for itself.
_NS_LOOP = _LOOP.replace('k < 4', 'k < N')
SEPARATE_CASES = FORWARD_CASES + [
    ('deduced_return_type_in_namespace',
     'namespace ns\n{\ntemplate <int N>\nauto f(int x)\n{\n#pragma HLS pipeline\n' + _NS_LOOP + '   return s;\n}\n\n'
     'inline int g(int x)\n{\n   return f<3>(x);\n}\n} // namespace ns\n\n'
     'int top(int x)\n{\n   return ns::g(x) + ns::f<5>(x);\n}\n',
     ['_ZN2ns1fILi3EEEDai', '_ZN2ns1fILi5EEEDai'], {'_ZN2ns1fILi3EEEDai': 1, '_ZN2ns1fILi5EEEDai': 1}, False),
    ('constant_evaluation_in_namespace',
     'namespace ns\n{\ntemplate <int N>\nconstexpr int f(int x)\n{\n#pragma HLS pipeline\n' + _NS_LOOP +
     '   return s;\n}\n\nconstexpr int c = f<3>(2);\n} // namespace ns\n\n'
     'int top(int x)\n{\n   return ns::c + ns::f<3>(x) + ns::f<5>(x);\n}\n',
     ['_ZN2ns1fILi3EEEii', '_ZN2ns1fILi5EEEii'], {'_ZN2ns1fILi3EEEii': 1, '_ZN2ns1fILi5EEEii': 1}, False),
]
# A member function defined in its class reaches the plugin before the function template written before it in the same
# namespace: it must not take the pragma of the template. A pragma written before a C++11 attribute or an extern "C",
# which Clang leaves out of the declaration, is still the pragma of the function.
SEPARATE_CASES += [
    ('template_before_inline_method_in_namespace',
     'namespace example\n{\n#pragma HLS pipeline II=2\ntemplate <class T>\nT foo(T x)\n{\n'
     '   for(int i = 0; i < 4; i++)\n      x += i;\n   return x;\n}\n'
     'struct X\n{\n   int bar(int x)\n   {\n      return x;\n   }\n};\n} // namespace example\n\n'
     'int top(int a)\n{\n   return example::foo(a);\n}\n',
     ['_ZN7example3fooIiEET_S1_'], {'_ZN7example3fooIiEET_S1_': 1, '_Z3topi': 0}, False),
    ('cxx11_attribute',
     '#pragma HLS pipeline\n[[gnu::noinline]] int g(int x)\n{\n' + _LOOP + '   return s;\n}\n',
     ['_Z1gi'], {'_Z1gi': 1}, False),
    ('extern_c',
     '#pragma HLS pipeline\nextern "C" int e(int x)\n{\n' + _LOOP + '   return s;\n}\n',
     ['e'], {'e': 1}, False),
]
# The functions reach the plugin out of source order, and the declarations are compared, not the text in between: a
# pragma is taken by the function written after it, even when another function declared before it or a member
# function whose definition is analyzed first reaches the plugin earlier, or when a macro or an inactive preprocessor
# branch separates it from the declaration.
_BAR = 'int bar(int x)\n{\n   for(int i = 0; i < 3; i++)\n      x += i;\n   return x;\n}\n'
_FOO = ('#pragma HLS pipeline II=2\ntemplate <class T>\nT foo(T x)\n{\n'
        '   for(int i = 0; i < 4; i++)\n      x += i;\n   return x;\n}\n')
_IFDEF = ('#pragma HLS pipeline II=2\n#ifdef USE_LONG\nlong foo(long x)\n#else\nint foo(int x)\n#endif\n{\n'
          '   for(int i = 0; i < 4; i++)\n      x += i;\n   return x;\n}\n')
SEPARATE_CASES += [
    ('declaration_before_template_in_namespace',
     'namespace example\n{\nint bar(int);\n' + _FOO + _BAR + '} // namespace example\n\n'
     'int top(int a)\n{\n   return example::foo(a) + example::bar(a);\n}\n',
     ['_ZN7example3fooIiEET_S1_'], {'_ZN7example3fooIiEET_S1_': 1, '_ZN7example3barEi': 0}, False,
     [r'name="example::foo" pipeline_ii="2"']),
    ('template_in_nested_namespace_before_declaration',
     'namespace outer\n{\nnamespace inner\n{\n' + _FOO + '} // namespace inner\nint bar(int);\n' + _BAR +
     '} // namespace outer\n\nint top(int a)\n{\n   return outer::inner::foo(a) + outer::bar(a);\n}\n',
     ['_ZN5outer5inner3fooIiEET_S2_'], {'_ZN5outer5inner3fooIiEET_S2_': 1, '_ZN5outer3barEi': 0}, False,
     [r'name="outer::inner::foo" pipeline_ii="2"']),
    ('member_declaration_defined_out_of_class',
     'namespace example\n{\nstruct X\n{\n#pragma HLS pipeline II=2\n   int foo(int x);\n};\n'
     'int X::foo(int x)\n{\n' + _LOOP + '   return s;\n}\n} // namespace example\n',
     ['_ZN7example1X3fooEi'], {'_ZN7example1X3fooEi': 1}, False, [r'name="example::X::foo" pipeline_ii="2"']),
    ('attribute_macro',
     '#define NOINLINE [[gnu::noinline]]\n#pragma HLS pipeline\nNOINLINE int g(int x)\n{\n' + _LOOP +
     '   return s;\n}\n',
     ['_Z1gi'], {'_Z1gi': 1}, False),
    ('attribute_macro_interface',
     '#define NOINLINE [[gnu::noinline]]\n#pragma HLS interface port=x mode=m_axi offset=direct bundle=gmem\n'
     'NOINLINE int foo(int* x)\n{\n   return *x;\n}\n',
     [], {'_Z3fooPi': 0}, False, [r'<bundle mode="m_axi" name="gmem">', r'bundle="gmem"[^>]*port="x"']),
    ('inactive_preprocessor_branch', _IFDEF, ['_Z3fooi'], {'_Z3fooi': 1}, False, [r'name="foo" pipeline_ii="2"']),
    ('active_preprocessor_branch', '#define USE_LONG\n' + _IFDEF, ['_Z3fool'], {'_Z3fool': 1}, False,
     [r'name="foo" pipeline_ii="2"']),
]
# The pragma written before a declaration in a header, the definition in the file that includes it: the text of a case
# can be {file name: content}, the file compiled being case.cpp.
SEPARATE_CASES += [
    ('header_declaration',
     {'api.h': '#pragma HLS pipeline II=2\nint f(int x);\n',
      'case.cpp': '#include "api.h"\n\nint f(int x)\n{\n' + _LOOP + '   return s;\n}\n'},
     ['_Z1fi'], {'_Z1fi': 1}, False),
    ('header_declaration_other_definition_first',
     {'api.h': '#pragma HLS pipeline\nint h(int x);\n',
      'case.cpp': '#include "api.h"\n\nint other(int x)\n{\n' + _LOOP + '   return s + h(x);\n}\n\n'
                  'int h(int x)\n{\n' + _LOOP + '   return s;\n}\n'},
     ['_Z1hi'], {'_Z1hi': 1, '_Z5otheri': 0}, False),
    ('header_template_declaration',
     {'api.h': '#pragma HLS pipeline\ntemplate <class T>\nT t(T x);\n',
      'case.cpp': '#include "api.h"\n\ntemplate <class T>\nT t(T x)\n{\n' + _LOOP.replace('int s', 'T s') +
                  '   return s;\n}\n\nint use(int x)\n{\n   return t(x) + t(x + 1);\n}\n'},
     ['_Z1tIiET_S0_'], {'_Z1tIiET_S0_': 1, '_Z3usei': 0}, False),
]


def compile_with_plugin(clang, plugin, work, source, out_ir, extra=()):
    plugin_arg = ['-Xclang', '-plugin-arg-ASTAnalyzer', '-Xclang']
    cmd = [clang, '-fplugin=' + str(plugin.resolve()), '-Xclang', '-add-plugin', '-Xclang', 'ASTAnalyzer']
    cmd += plugin_arg + ['-action'] + plugin_arg + ['analyze'] + plugin_arg + ['-action'] + plugin_arg + ['optimize']
    cmd += plugin_arg + ['-outputdir'] + plugin_arg + [str(work)]
    cmd += list(extra) + ['-O2', '-Xclang', '-disable-llvm-passes', '-S', '-emit-llvm', str(source), '-o', str(out_ir)]
    # Python 3.5 (the CI container): no capture_output/text arguments.
    result = subprocess.run(cmd, cwd=str(work), universal_newlines=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=dict(os.environ, TMPDIR=str(work)))
    return cmd, result


def check_ii_values(clang, plugin, tmp):
    """Return the failures of the II validation cases."""
    failures = []
    for index, (value, expected) in enumerate(II_CASES):
        work = Path(tmp) / 'ii{}'.format(index)
        work.mkdir()
        source = work / 'ii.cpp'
        source.write_text('int f(int x)\n{\n#pragma HLS pipeline II=' + value + '\n   return x + 1;\n}\n')
        cmd, result = compile_with_plugin(clang, plugin, work, source, work / 'ii.ll')
        if expected is None:
            if not result.returncode or 'initiation interval must be an integer' not in result.stderr:
                failures.append('II={}: not rejected\n{}\n{}'.format(value, ' '.join(cmd), result.stderr))
            continue
        if result.returncode:
            failures.append('II={}: rejected\n{}\n{}'.format(value, ' '.join(cmd), result.stderr))
            continue
        arch = (work / 'architecture.xml').read_text()
        if not re.search(r'pipeline_ii="' + expected + r'"', arch):
            failures.append('II={}: pipeline_ii="{}" not found in architecture.xml\n{}'.format(value, expected, arch))
    return failures


def check_separate_cases(clang, plugin, tmp):
    """Return the failures of SEPARATE_CASES."""
    failures = []
    for name, text, pipelined, unrolled, warning, *xml_patterns in SEPARATE_CASES:
        work = Path(tmp) / ('case_' + name)
        work.mkdir()
        for file_name, content in (text.items() if isinstance(text, dict) else [('case.cpp', text)]):
            (work / file_name).write_text(content)
        source = work / 'case.cpp'
        cmd, result = compile_with_plugin(clang, plugin, work, source, work / 'case.ll', ['-std=c++14'])
        if result.returncode:
            failures.append('{}: compilation failed\n{}\n{}'.format(name, ' '.join(cmd), result.stderr))
            continue
        if warning != ('HLS pragma not associated to any decl' in result.stderr):
            failures.append('{}: "not associated" warning {}expected\n{}'.format(name, '' if warning else 'not ',
                                                                                  result.stderr))
        arch = (work / 'architecture.xml').read_text()
        # The name of an instantiation holds '&lt;N>': match within the line rather than up to the next '>'.
        frp = set(re.findall(r'<function [^\n]*?symbol="([^"]+)"[^\n]*?pipeline_style="frp"', arch) +
                  re.findall(r'<function [^\n]*?pipeline_style="frp"[^\n]*?symbol="([^"]+)"', arch))
        if frp != set(pipelined):
            failures.append('{}: pipelined functions {}, expected {}\n{}'.format(name, sorted(frp), pipelined, arch))
        for pattern in (xml_patterns[0] if xml_patterns else []):
            if not re.search(pattern, arch):
                failures.append('{}: architecture.xml does not match {}\n{}'.format(name, pattern, arch))
        requests = loop_requests((work / 'case.ll').read_text())
        for function, expected in unrolled.items():
            got = sum('llvm.loop.unroll.full' in r for r in requests.get(function, []))
            if function not in requests or got != expected:
                failures.append('{}: {} has {} fully unrolled loops, expected {}'.format(name, function, got, expected))
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--plugin', required=True, type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='function-pipeline-unroll-') as tmp:
        work = Path(tmp)
        source = work / 'function_pipeline.cpp'
        source.write_text(SOURCE)
        out_ir = work / 'function_pipeline.ll'
        cmd, result = compile_with_plugin(args.clang, args.plugin, work, source, out_ir)
        if result.returncode:
            print(' '.join(cmd))
            print(result.stderr)
            return 1
        ir = out_ir.read_text()
        requests = loop_requests(ir)
        failures = []
        for name, expected in EXPECTED.items():
            if name not in requests:
                failures.append('{}: not defined in the IR'.format(name))
                continue
            loops = requests[name]
            got = (sum('llvm.loop.unroll.full' in r for r in loops), sum('llvm.loop.unroll.disable' in r for r in loops))
            if got != expected:
                failures.append('{}: (full, disable) loops = {}, expected {}'.format(name, got, expected))
        arch = (work / 'architecture.xml').read_text()
        for symbol in ('_Z9pipelinedi', '_Z9keep_useri', '_Z4tmplILi3EEii', '_Z4tmplILi5EEii', '_ZN2ns6kernelILi4EEEii'):
            if not re.search(r'pipeline_style="frp"[^>]*symbol="' + re.escape(symbol) + r'"', arch) and \
               not re.search(r'symbol="' + re.escape(symbol) + r'"[^>]*pipeline_style="frp"', arch):
                failures.append('architecture.xml: {} is not pipelined'.format(symbol))
        for symbol in ('_Z10after_tmpli', '_ZN2ns7WrapperILi4EE3runEi', '_Z11use_wrapperi'):
            if re.search(r'<function [^>]*pipeline_style="frp"[^>]*symbol="' + re.escape(symbol) + r'"', arch):
                failures.append('architecture.xml: {} took a pipeline pragma of another function'.format(symbol))
        if failures:
            print('\n'.join(failures))
            print(ir)
            print(arch)
            return 1
        failures = check_ii_values(args.clang, args.plugin, tmp)
        failures += check_separate_cases(args.clang, args.plugin, tmp)
        if failures:
            print('\n'.join(failures))
            return 1
    print('function pipeline unroll: passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
