#!/usr/bin/env python3
# Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
"""Check the warning of the ASTAnalyzer plugin on pointer arithmetic over a record through a converted pointer.

((int *)&s)[i] walks a record word by word: past its first member it is undefined behavior in C and C++, which
bambu assumes absent (the CSROA plugin may split a static record into one object per field). LLVM IR cannot tell the
walk from an index of the first field, so the plugin warns on the source. Every line marked WARN below must get the
warning, once, and no other line: indexing a field, walking the bytes, reading the first member, index 0, a decayed
field array, a record with one field and a cast that only changes the qualifiers of the record are well defined;
a record that starts with a scalar, a union, a pointer assigned after its initialization, a cast to another
record type (a base to derived cast) and the difference of two pointers are not reported, since
the split cannot cut them or the pointer may not be the converted one. A template instantiated with several types
is reported once.

The converted pointer is followed through the implicit conversion of a void pointer in C (int *p = (void *)&s) and
into the functions it is passed to, down through the calls they make: a function that walks its parameter is reported
at the call, one that only reads its first element is not. Where the pointer is no longer followed, the warning is
given there: passed to a function without a body or through a function pointer, stored in a global, a member, an
aggregate or through a reference, or returned, also by a function it is passed to. A member operator and a
constructor are followed as functions are. A variadic argument (printf("%p", p)) is not reported, nor a call in a
template that depends on its arguments, whose instantiations are followed instead.

Each warning is checked by kind: WARN for a walk where the pointer is converted, WARN-CALL for a walk in a function it
is passed to ("in 'f'"), WARN-ESCAPE for a pointer that goes where it is not followed.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

C_SOURCE = r'''
struct S { int a[4]; int b[4]; int n; };
struct R { unsigned data[8]; unsigned head; unsigned sum; };
struct One { int a[4]; };
static struct S s;
static struct R r;
static struct One one;
int walk(void)
{
   const int* w = (const int*)&s;
   int sum = 0;
   for(unsigned i = 0; i < sizeof(s) / sizeof(int); i++)
      sum += w[i]; /* WARN */
   return sum;
}
int direct(unsigned i)
{
   return ((int*)&s)[i]; /* WARN */
}
int bump(void)
{
   int* p = (int*)&s;
   int t = 0;
   for(int i = 0; i < 9; i++)
      t += *p++; /* WARN */
   return t;
}
int offset(unsigned i)
{
   int* p = (int*)&s;
   return *(p + i); /* WARN */
}
int legit_field(unsigned k)
{
   return r.data[r.head] + s.a[k & 3];
}
int legit_bytes(unsigned i)
{
   return ((unsigned char*)&s)[i];
}
int legit_first(void)
{
   return *(int*)&s + ((int*)&s)[0];
}
int legit_decay(unsigned i)
{
   int* p = s.b;
   return p[i];
}
int legit_one(unsigned i)
{
   return ((int*)&one)[i];
}
struct P { int a, b; };
int legit_qualified(struct P a[2])
{
   return ((const struct P*)a)[1].b + ((volatile struct P*)a)[0].a;
}
struct G2 { int a[2]; int n; };
static struct G2 g2[2];
int decayed(unsigned i)
{
   return ((int*)g2)[i]; /* WARN */
}
int decayed_variable(unsigned i)
{
   int* p = (int*)g2;
   return p[i]; /* WARN */
}
int step(unsigned i)
{
   int* p = (int*)&s;
   p += i; /* WARN */
   return *p;
}
struct V { float x, y, z; };
static struct V v;
float legit_scalar_first(unsigned i)
{
   return ((float*)&v)[i];
}
union H { short h[4]; struct { int lo, hi; } p; };
static union H hu;
short legit_union(unsigned i)
{
   return ((short*)&hu)[i];
}
int legit_reassigned(unsigned i, int* q)
{
   int* p = (int*)&s;
   p = q;
   return p[i];
}
long legit_distance(struct S* x)
{
   return ((int(*)[4])x) - &x->a;
}
int from_void(unsigned i)
{
   int* p = (void*)&s;
   return p[i]; /* WARN */
}
static int helper(const int* p, unsigned i)
{
   return p[i];
}
static int helper_nested(const int* p, unsigned i)
{
   return helper(p, i);
}
static int helper_first(const int* p)
{
   return p[0];
}
int external(const int* p, unsigned i);
int through_helper(unsigned i)
{
   return helper((const int*)&s, i); /* WARN-CALL */
}
int through_nested(unsigned i)
{
   const int* p = (const int*)&s;
   return helper_nested(p, i); /* WARN-CALL */
}
int legit_helper_first(void)
{
   return helper_first((const int*)&s);
}
int through_external(unsigned i)
{
   return external((const int*)&s, i); /* WARN-ESCAPE */
}
static int* kept;
void keep(void)
{
   kept = (int*)&s; /* WARN-ESCAPE */
}
int later(unsigned i)
{
   return kept[i];
}
struct Holder { int* p; };
static struct Holder holder = { (int*)&s }; /* WARN-ESCAPE */
int* give(void)
{
   return (int*)&s; /* WARN-ESCAPE */
}
static int pick(const int* p, unsigned i, const int* q)
{
   return p[0] + q[i];
}
int second_parameter(unsigned i)
{
   int x = pick((const int*)&s, i, &one.a[0]);
   return x + pick(&one.a[0], i, (const int*)&s); /* WARN-CALL */
}
static const int* identity(const int* p)
{
   return p;
}
int through_identity(unsigned i)
{
   return identity((const int*)&s)[i]; /* WARN-ESCAPE */
}
static const int* saved;
static void save(const int* p)
{
   saved = p;
}
void through_save(void)
{
   save((const int*)&s); /* WARN-ESCAPE */
}
int through_pointer(int (*f)(const int*, unsigned), unsigned i)
{
   return f((const int*)&s, i); /* WARN-ESCAPE */
}
int legit_printf(const char* fmt, ...);
int legit_variadic(void)
{
   return legit_printf("%p", (const int*)&s);
}
'''

CXX_SOURCE = r'''
struct S
{
   int a[4];
   int b[4];
   int n;
};
static S s;
template <class T>
T walk(unsigned n)
{
   auto w = reinterpret_cast<const T*>(&s);
   T t = 0;
   for(unsigned i = 0; i < n; i++)
      t += w[i]; // WARN
   return t;
}
int use(unsigned n)
{
   return walk<int>(n) + walk<char>(n) + walk<short>(n);
}
struct B
{
   int a[2];
};
struct D : B
{
   int n;
};
static D d;
int derived(unsigned i)
{
   return reinterpret_cast<int*>(&d)[i]; // WARN
}
struct B2
{
   int a[2];
   int n;
};
struct E : B2
{
   int tag;
};
E objects[2];
int legit_downcast(B2* p)
{
   return static_cast<E*>(p)[1].tag;
}
int legit(unsigned i)
{
   return s.b[i & 3];
}
int legit_const(S* a, unsigned i)
{
   return static_cast<const S*>(a)[i].n + const_cast<S*>(static_cast<const S*>(a))[1].n;
}
int through_void(unsigned i)
{
   const int* q = static_cast<const int*>(static_cast<const void*>(&s));
   return q[i]; // WARN
}
struct Keeper
{
   const int* p;
   Keeper() : p(reinterpret_cast<const int*>(&s)) // WARN-ESCAPE
   {
   }
};
int kept(unsigned i)
{
   return Keeper().p[i];
}
struct Walker
{
   int sum;
   explicit Walker(const int* p) : sum(p[0] + p[1])
   {
   }
   int operator()(const int* p, unsigned i) const
   {
      return p[i];
   }
};
int through_constructor()
{
   return Walker(reinterpret_cast<const int*>(&s)).sum; // WARN-CALL
}
int through_operator(unsigned i)
{
   return Walker(&s.n)(reinterpret_cast<const int*>(&s), i); // WARN-CALL
}
static int nowalk(const int* p, int)
{
   return p[0];
}
static int nowalk(const int* p, long)
{
   return p[0];
}
template <class T>
int dependent(T t)
{
   return nowalk(reinterpret_cast<const int*>(&s), t);
}
int legit_dependent_call()
{
   return dependent<int>(1) + dependent<long>(2);
}
static void out(const int* p, const int*& o)
{
   o = p;
}
int through_reference_parameter(unsigned i)
{
   const int* q = nullptr;
   out(reinterpret_cast<const int*>(&s), q); // WARN-ESCAPE
   return q[i];
}
int through_reference(unsigned i)
{
   const int* q = nullptr;
   const int*& r = q;
   r = reinterpret_cast<const int*>(&s); // WARN-ESCAPE
   return q[i];
}
'''

WARNING = re.compile(r':(\d+):\d+: warning: (.*)$', re.M)
KINDS = {
    'WARN': lambda text: text.startswith('pointer arithmetic on ') and " in '" not in text,
    'WARN-CALL': lambda text: text.startswith('pointer arithmetic on ') and " in '" in text,
    'WARN-ESCAPE': lambda text: text.startswith('a pointer to ') and 'where bambu does not follow it' in text,
}


def expected_lines(source):
    expected = {}
    for n, line in enumerate(source.split('\n'), 1):
        marker = re.search(r'WARN(-CALL|-ESCAPE)?', line)
        if marker:
            expected[n] = marker.group(0)
    return expected


def check(clang, plugin, work, name, source, language):
    path = work / name
    path.write_text(source)
    plugin_arg = ['-Xclang', '-plugin-arg-ASTAnalyzer', '-Xclang']
    cmd = [clang, '-fplugin=' + str(plugin.resolve()), '-Xclang', '-add-plugin', '-Xclang', 'ASTAnalyzer']
    cmd += plugin_arg + ['-action'] + plugin_arg + ['analyze'] + plugin_arg + ['-action'] + plugin_arg + ['optimize']
    cmd += plugin_arg + ['-outputdir'] + plugin_arg + [str(work)]
    cmd += language + ['-O0', '-S', '-emit-llvm', str(path), '-o', str(work / (name + '.ll'))]
    # Python 3.5 (the CI container): no capture_output/text arguments.
    result = subprocess.run(cmd, cwd=str(work), universal_newlines=True, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=dict(os.environ, TMPDIR=str(work)))
    if result.returncode:
        return ['{}: exit code {}\n{}\n{}'.format(name, result.returncode, ' '.join(cmd), result.stderr)]
    found = {}
    for m in WARNING.finditer(result.stderr):
        found.setdefault(int(m.group(1)), []).append(m.group(2))
    expected = expected_lines(source)
    failures = []
    if sorted(found) != sorted(expected):
        failures.append('{}: warnings on lines {}, expected {}'.format(name, sorted(found), sorted(expected)))
    for n, kind in sorted(expected.items()):
        texts = found.get(n, [])
        if len(texts) != 1 or not KINDS[kind](texts[0]):
            failures.append('{}: line {}: expected one {} warning, got {}'.format(name, n, kind, texts))
    if failures:
        failures.append(result.stderr)
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--plugin', required=True, type=Path)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix='record-walk-') as tmp:
        work = Path(tmp)
        failures = check(args.clang, args.plugin, work, 'record_walk.c', C_SOURCE, ['-x', 'c'])
        failures += check(args.clang, args.plugin, work, 'record_walk.cpp', CXX_SOURCE, ['-x', 'c++', '-std=c++14'])
    if failures:
        print('\n'.join(failures))
        return 1
    print('record walk warning: passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
