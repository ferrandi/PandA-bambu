"""Check the fork arguments before mem2reg can fold the loads."""
import argparse
import re
import subprocess

SOURCE = """
extern void consume(signed char);
void kernel(signed char n) {
#pragma omp parallel num_threads(2)
  consume(n);
#pragma omp parallel num_threads(2)
  consume(n);
}
"""


FIELDS = """
typedef struct { int scale; int bias; } Params;
extern void consume(int);
extern void publish(int *);
void kernel(int x, int y) {
  Params p;
  p.scale = x;
  p.bias = y;
#ifdef PUBLISH_FIELD
  publish(&p.bias);
#endif
#pragma omp parallel num_threads(2)
  consume(p.scale + p.bias);
}
"""


HELPER = """
static __attribute__((noinline)) void limit(int *value, int bound) {
  if (*value > bound)
    *value = bound;
}
extern void consume(int);
void kernel(int gain) {
  limit(&gain, 5);
#pragma omp parallel num_threads(2)
  consume(gain);
}
"""


ALIASED = """
int out;
void kernel(void) {
  int n = 0;
  int *p = &n;
#pragma omp parallel num_threads(1)
  {
    *p = 1;
    out = n;
  }
}
"""


OTHER_FORK = """
extern void publish(int *);
extern void consume(int);
void kernel(int n) {
#pragma omp parallel num_threads(1)
  publish(&n);
#pragma omp parallel num_threads(1)
  consume(n);
}
"""


# The first fork matches the load, but the second passes wider storage.
# Both calls must preserve the address, as must a volatile capture.
OPAQUE = """
declare void @__kmpc_fork_call(ptr, i32, ptr, ...)
declare void @consume(i8)
define void @kernel() {
  %byte = alloca i8
  %word = alloca i32
  %shared = alloca i8
  call void (ptr, i32, ptr, ...) @__kmpc_fork_call(ptr null, i32 2, ptr @kernel.omp_outlined, ptr %byte, ptr %shared)
  call void (ptr, i32, ptr, ...) @__kmpc_fork_call(ptr null, i32 2, ptr @kernel.omp_outlined, ptr %word, ptr %shared)
  ret void
}
define internal void @kernel.omp_outlined(ptr %gtid, ptr %tid, ptr %n, ptr %v) {
  %x = load i8, ptr %n
  %y = load volatile i8, ptr %v
  call void @consume(i8 %x)
  call void @consume(i8 %y)
  ret void
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--opt', required=True)
    parser.add_argument('--plugin', required=True)
    parser.add_argument('--version', type=int, required=True)
    args = parser.parse_args()
    clang = [args.clang, '-fopenmp', '-O1', '-emit-llvm', '-S', '-x', 'c', '-', '-o', '-']
    opt = [args.opt]
    if args.version == 16:
        clang.extend(['-Xclang', '-no-opaque-pointers'])
        opt.append('-opaque-pointers=0')
    transform = [*opt, '-load-pass-plugin=' + args.plugin, '-passes=openmpBambu', '-verify-each', '-S', '-o', '-']

    def compile_and_transform(source, *flags):
        raw = subprocess.check_output([*clang, *flags], input=source, text=True)
        ir = subprocess.check_output(transform, input=raw, text=True)
        # The LLVM verifier can accept a load whose type disagrees with the typed pointer.
        subprocess.run([*opt, '-disable-output'], input=ir, text=True, check=True)
        return ir

    ir = compile_and_transform(SOURCE)
    if len(re.findall(r'call .*@__kmp_bambu_fork_call\(.*?, i8 %[^,)]+\)', ir)) != 2:
        raise RuntimeError(f'Expected the captured byte by value at both fork calls\n{ir}')

    if not re.search(r'define internal void @[^ (]*omp_outlined[^(]*\(i8 %', ir):
        raise RuntimeError(f'Expected the outlined function to take a byte\n{ir}')

    # Only the typed-pointer path currently supports splitting a captured struct.
    if args.version in (13, 16):
        ir = compile_and_transform(FIELDS)
        if not re.search(r'call .*@__kmp_bambu_fork_call\(.*, i32 %[\w.]+, i32 %[\w.]+\)', ir):
            raise RuntimeError(f'Expected both locally initialized fields by value\n{ir}')

        ir = compile_and_transform(FIELDS, '-DPUBLISH_FIELD')
        if not re.search(r'call .*@__kmp_bambu_fork_call\(.*, %struct.Params\* %[\w.]+\)', ir):
            raise RuntimeError(f'Expected the struct by reference when a field address escapes\n{ir}')

    # The helper may write through its nocapture argument. Pass the updated value.
    ir = compile_and_transform(HELPER)
    if not re.search(r'call [^\n]*@limit\(.*?(%[\w.]+) = load i32,.*?'
                     r'call [^\n]*@__kmp_bambu_fork_call\([^\n]*, i32 \1\)', ir, re.S):
        raise RuntimeError(f'Expected gain to be loaded after limit and passed by value\n{ir}')

    ir = compile_and_transform(ALIASED)
    # p can be passed by value, but n must be reloaded after the write through p.
    body = re.search(r'define internal void @[^ (]*omp_outlined[^(]*\((.*?)\n}', ir, re.S)
    if not body or not re.search(r'store i32 1,.*?(%[\w.]+) = load i32,.*?store i32 \1, [^\n]*@out',
                                 body.group(1), re.S):
        raise RuntimeError(f'Expected the read of n after the write through p\n{ir}')

    ir = compile_and_transform(OTHER_FORK)
    if len(re.findall(r'call .*@__kmp_bambu_fork_call\(.*, (?:ptr|i32\*) %[^,)]+\)', ir)) != 2:
        raise RuntimeError(f'Expected both forks to preserve the published address\n{ir}')

    if args.version == 19:
        ir = subprocess.check_output(transform, input=OPAQUE, text=True)
        for arg in ('byte', 'word'):
            if not re.search(r'call .*@__kmp_bambu_fork_call\(.*ptr %' + arg + r', ptr %shared\)', ir):
                raise RuntimeError(f'Incompatible or volatile capture passed by value\n{ir}')


if __name__ == '__main__':
    main()
