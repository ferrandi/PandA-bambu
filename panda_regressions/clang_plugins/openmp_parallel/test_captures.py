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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--opt', required=True)
    parser.add_argument('--plugin', required=True)
    args = parser.parse_args()
    clang = [args.clang, '-Xclang', '-no-opaque-pointers', '-fopenmp', '-O1', '-emit-llvm', '-S', '-x', 'c', '-', '-o', '-']
    opt = [args.opt, '-opaque-pointers=0']
    raw = subprocess.check_output(clang, input=SOURCE, text=True)
    ir = subprocess.check_output([*opt, '-load-pass-plugin=' + args.plugin, '-passes=openmpBambu',
                                  '-verify-each', '-S', '-o', '-'], input=raw, text=True)
    # The LLVM verifier can accept a load whose type disagrees with the typed pointer.
    subprocess.run([*opt, '-disable-output'], input=ir, text=True, check=True)
    if not re.search(r'call .*@__kmp_bambu_fork_call\(.*?, i8 %[^,)]+\)', ir):
        raise RuntimeError(f'Expected the captured byte by value at the fork call\n{ir}')


if __name__ == '__main__':
    main()
