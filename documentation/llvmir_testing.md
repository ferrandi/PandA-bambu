# Testing the LLVM IR passes

The LLVM passes of the customSROA plugin are tested on small LLVM IR files, the
`.ll` files under [`panda_regressions/clang_plugins/`](../panda_regressions/clang_plugins/).
Each test runs `opt` with the plugin on one file and checks the result against
the directives written as comments in that file.

The runner is [`run_ir_case.cmake`](../panda_regressions/clang_plugins/run_ir_case.cmake).
It needs only CMake and `opt`. Its checks follow the semantics of LLVM's
`FileCheck`, but it supports a smaller set of directives (see
[Differences from FileCheck](#differences-from-filecheck)).

| Directory | What it tests | Files for typed pointers |
|---|---|---|
| `dfconstarg` | `DFConstArgPass` | none |
| `copy_loop` | `CopyLoopForwardingPass`, `ImplicitCopyLoopMarkPass` | `*_typed.ll` |
| `static_state` | `StaticStatePromotionPass` | `*_typed.ll` |
| `field_split` | `StaticFieldSplitPass` | `*_typed.ll`, `*_typed_only.ll` |
| `array_partition` | array partitioning in CSROA | `*_typed_only.ll` |
| `transform_remarks` | the remarks of `-panda-transform-remarks` | `*_typed_only.ll` |

The other directories under `clang_plugins/` hold C++ and Python tests that do
not use this runner.

## Running the tests

The tests are registered in CTest for each LLVM version from 13 whose plugin is
built, when `BUILD_TESTING` is on. A test is named
`<directory>_<file>_clang<version>` and has the labels `frontend`,
`<directory>` and `clang-<version>`:

```bash
ctest --test-dir build -L static_state --output-on-failure
ctest --test-dir build -R '^static_state_keep_clang16$' --output-on-failure
```

The file name selects the LLVM versions:

- The files for typed pointers run with LLVM 13 to 16. LLVM 16 gets
  `-opaque-pointers=0`, as Bambu runs it.
- The others use opaque pointers and run with LLVM 16 and later, except those of
  `dfconstarg`, which run with every version.

To run one file by hand:

```bash
cmake -DOPT=<opt> -DPLUGIN=<customSROA opt plugin>.so -DCASE=<file>.ll \
      -DWORK=<work directory> [-DOPT_ARGS=<opt arguments>] \
      -P panda_regressions/clang_plugins/run_ir_case.cmake
```

The runner **deletes and recreates** the `WORK` directory. The output IR is left
there as `<name>.out.ll` (`<case>/run/<case>.out.ll` for a file with several
cases).

## Writing a test

```llvm
; CASE: promote_counter
; The static is only used by the loop of @top: it is loaded once, before the loop, and stored at the exit.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: store i32 {{%[a-z.]+}}, ptr @cnt
; EXPECT-IMPLICIT-NOT: %v = load
@cnt = internal global i32 0, align 4

define void @top(i32 %n) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = load i32, ptr @cnt, align 4
  %v.next = add i32 %v, %i
  store i32 %v.next, ptr @cnt, align 4
  %i.next = add i32 %i, 1
  %more = icmp slt i32 %i.next, %n
  br i1 %more, label %loop, label %exit

exit:
  ret void
}
```

A new `.ll` file in one of the directories above is registered at the next
build.

- **Several cases in a file.** Each `; CASE: <name>` line (letters, digits and
  `_`) starts a separate module, which runs on its own. The text before the
  first one is put in front of every case. A file without `CASE` is one case.
- **Architecture file.** When `<file>.xml` exists next to `<file>.ll`, each case
  gets a copy of it as `architecture.xml`, which the pass can read and change.
- **Top function.** The plugin is told that the top function is `top`.
- **Comments.** A comment line of the form `; WORD: text`, with `WORD` in
  capitals and hyphens, is read as a directive, and an unknown one is an error. Do not
  write `; NOTE: ...`.
- **Spelling.** A directive starts its line (spaces before it are allowed), and
  needs one space after the `;` and one after the `:`. A comment that looks like a
  malformed `EXPECT`, `PASSES`, `ARGS` or `CASE` (`; EXPECT_NOT: x`, `; EXPECT:x`,
  `;EXPECT: x`, `; expect: x`, `; EXPECT x`, `; Passes: x`, `; ARGS : x`) is an
  error, and so is a directive commented out with `;;`: delete a check instead.
  A directive after an instruction (`ret void ; EXPECT: x`) is a plain comment.

### What is always checked

Unless the case has an `EXPECT-ERROR`:

- `opt` must succeed, and its output must pass the LLVM verifier in a second run
  without the plugin.
- With `-panda-transform-remarks` in the arguments, `opt` also runs without it,
  and the output IR and `architecture.xml` must be the same: the remarks must
  not change what the passes do.

## Directives

### Setup

| Directive | Meaning |
|---|---|
| `CASE: <name>` | Starts a case. |
| `PASSES: <pipeline>` | The `opt` pipeline. Default: `dfConstArg,verify`. |
| `ARGS: <arguments>` | More arguments for `opt`. Can be repeated. |

### Checks

There are three outputs to check: the output IR, `architecture.xml`, and the
error output of `opt`, where the remarks are printed.

| Check | Output IR | `architecture.xml` | Error output |
|---|---|---|---|
| The text is present, in order | `EXPECT` | `EXPECT-XML` | `EXPECT-STDERR` |
| The text is absent between two matches | `EXPECT-NOT` | `EXPECT-XML-NOT` | `EXPECT-STDERR-NOT` |
| The text is absent everywhere | `EXPECT-IMPLICIT-NOT` | `EXPECT-XML-IMPLICIT-NOT` | `EXPECT-STDERR-IMPLICIT-NOT` |

| Directive | Meaning |
|---|---|
| `EXPECT-BLOCK: <label> <text>` | The basic block `<label>` contains the text. |
| `EXPECT-NOT-BLOCK: <label> <text>` | The basic block `<label>` does not contain the text. |
| `EXPECT-ERROR: <text>` | `opt` fails, and its error output contains the text, in order as for `EXPECT`. The other checks of the case are skipped. |

## Semantics

### Order

Each output has its own cursor, which starts at the beginning. `EXPECT` searches
from the cursor for the first match and moves the cursor just after it. The
`EXPECT` lines must therefore be in the order of the output, and two equal lines
need two matches. A text that is only present before the cursor fails with
`has it only before the end of the previous match`.

`EXPECT-XML` and `EXPECT-STDERR` do the same on their own output, so their order
relative to the `EXPECT` lines does not matter.

### Absence

`EXPECT-NOT` covers only the text between the match of the `EXPECT` before it
and the match of the one after it. Without an `EXPECT` before it, it starts at
the beginning of the output; without one after it, it goes to the end.

`EXPECT-IMPLICIT-NOT` covers the whole output. Its position in the file does not
matter, and it does not move the cursor.

**Use `EXPECT-IMPLICIT-NOT` unless the position is what the test is about.** An
`EXPECT-NOT` in the wrong place always passes. Here the store is in the loop,
while a wrong promotion would add its load before it, in the entry block:

```llvm
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: x.promoted
; EXPECT-IMPLICIT-NOT: x.promoted
```

The `EXPECT-NOT` looks only after the store and misses the load; the
`EXPECT-IMPLICIT-NOT` looks at the whole output and finds it.

After writing an absence check, break the case on purpose (for example, remove
what blocks the transformation) and see that the test fails.

### Blocks

The directives on a block look at the whole block, in any order, and do not use
or move the cursor. A block goes from its label to the next blank line. The label
is searched in the whole module and the first one found is used: when several
functions have a block with the same name, give the one to check a unique label.

### Texts

- A text matches anywhere in a line; it does not have to be the whole line.
- A run of spaces and tabs counts as one space, in the text and in the output.
  Spaces at the two ends of the text are dropped.
- `{{...}}` holds a
  [CMake regular expression](https://cmake.org/cmake/help/latest/command/string.html#regex-specification),
  which matches inside one line. It has no `\d`, `\w` or `{n}`. Everything
  outside the braces is literal.

## Differences from FileCheck

| FileCheck | Here |
|---|---|
| `CHECK`, `CHECK-NOT` | `EXPECT`, `EXPECT-NOT`, with the same meaning |
| `--implicit-check-not=<text>` | `EXPECT-IMPLICIT-NOT: <text>` |
| `{{regex}}` | Supported, with the syntax of CMake |
| `CHECK-LABEL` | Not supported. Put the functions in separate cases, or use `EXPECT-BLOCK`. |
| `CHECK-NEXT`, `CHECK-SAME`, `CHECK-EMPTY`, `CHECK-DAG`, `CHECK-COUNT` | Not supported |
| `[[VAR:regex]]` | Not supported: `[[` is literal text. Name the values in the input IR. |
| No equivalent | `EXPECT-BLOCK`, `EXPECT-NOT-BLOCK` |

An unsupported directive, such as `EXPECT-NEXT`, is an error.
