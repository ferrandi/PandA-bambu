"""Check the fork arguments before mem2reg can fold the loads."""
import argparse
import re
import subprocess

SOURCE = """
extern void consume(signed char);
void kernel(signed char n) {
#pragma omp parallel num_threads(2)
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
    raw = subprocess.check_output(clang, input=SOURCE, text=True)
    ir = subprocess.check_output(transform, input=raw, text=True)
    # The LLVM verifier can accept a load whose type disagrees with the typed pointer.
    subprocess.run([*opt, '-disable-output'], input=ir, text=True, check=True)
    if not re.search(r'call .*@__kmp_bambu_fork_call\(.*?, i8 %[^,)]+\)', ir):
        raise RuntimeError(f'Expected the captured byte by value at the fork call\n{ir}')

    if not re.search(r'define internal void @[^ (]*omp_outlined[^(]*\(i8 %', ir):
        raise RuntimeError(f'Expected the outlined function to take a byte\n{ir}')
    if args.version == 19:
        ir = subprocess.check_output(transform, input=OPAQUE, text=True)
        for arg in ('byte', 'word'):
            if not re.search(r'call .*@__kmp_bambu_fork_call\(.*ptr %' + arg + r', ptr %shared\)', ir):
                raise RuntimeError(f'Incompatible or volatile capture passed by value\n{ir}')


if __name__ == '__main__':
    main()
