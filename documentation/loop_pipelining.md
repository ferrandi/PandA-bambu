# Loop pipelining

`#pragma HLS loop_pipeline` asks Bambu to pipeline a loop: start a new
iteration every *II* cycles (the initiation interval) instead of waiting for
the previous iteration to finish.

```c
int sum(const int in[32], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS loop_pipeline II=2
      acc += in[i] * a + 3;
   }
   return acc;
}
```

## Syntax

```c
#pragma HLS loop_pipeline          /* smallest II Bambu can find */
#pragma HLS loop_pipeline II=N     /* exactly II=N, with N > 0 */
```

- `HLS`, `hls` and `bambu` are accepted as prefix; `II` is case-insensitive
  and spaces around `=` are allowed (`ii = 3`). `II=0` is the same as the bare
  pragma. Any other token is rejected with `Unexpected token`.
- The pragma goes **inside the braced body** of the loop, usually as its first
  line. It applies to the *innermost* loop that contains it; to pipeline the
  inner loop of a nest, put it in the inner loop's body.

## What the pragma changes

Without any pragma, Bambu already tries to pipeline every innermost loop whose
body is a single basic block after if-conversion. It searches the smallest II
and, when none works, silently schedules the loop without pipelining.

The pragma turns this into a requirement:

| | II chosen | when pipelining fails |
|---|---|---|
| no pragma | smallest feasible II | silent fallback to a non-pipelined schedule |
| `loop_pipeline` | smallest feasible II | error |
| `loop_pipeline II=N` | exactly N | error |

## Errors and warnings

The pragma is rejected with an error when:

| message | cause | fix |
|---|---|---|
| `#pragma HLS loop_pipeline must be placed inside a braced { } loop body` | unbraced loop or `if` body: in C++ the pragma would become the whole body and move the statement out of it (in C this is a parse error) | add `{ }` around the body |
| `Cannot bind pipeline annotation to loop: loop not found` | the pragma is not inside any loop | move it into the loop body |
| `Loop pipelining … requested by the user for loop (BBx) not possible: the loop contains nested loops` | pragma on an outer loop | put it in the innermost loop |
| `… not possible: the loop body has N basic blocks` | the body keeps control flow Bambu cannot if-convert (e.g. `break`, conditional calls to non-inlined functions) | simplify the body or let the callee be inlined |
| `Useless loop pipelining requested by the user for loop (BBx): minII=X >= maxII=Y` | the non-pipelined iteration is already as short as any legal II | remove the pragma |
| `Loop pipelining not possible with II=N requested by the user (minII=M)` | N is below the minimum II imposed by resources, multi-cycle operations or loop-carried dependencies | use `II>=M` |
| `Useless loop pipelining with II=N requested by the user (maxII=M)` | N is not shorter than the non-pipelined iteration | use a smaller II or remove the pragma |
| `Loop pipelining with II=N requested by the user not possible` | no schedule with exactly II=N was found | try a larger II or the bare pragma |
| `Loop pipelining not possible` | bare pragma, no II in `[minII, maxII)` could be scheduled | remove the pragma or simplify the body |

The pragma is ignored with a warning when a tool option disables pipelining
for that loop:

- `… ignored: loop pipelining is not supported with --discrepancy`
- `… ignored: the loop is not in LP-BB-list` (`--bambu-parameter=LP-BB-list=…`)

## Checking the result

The scheduling log reports the II chosen for every pipelined loop:

```
  Scheduling Information of function sum:
      minII=1
      maxII=7
      II=2 solution found for loop (BB3)
```

The same information is in `bambu_results.xml`, one `loop_<BB>` node per
pipelined loop under the function in `hls_results`:

```xml
<hls_results>
   <function_430302 id="430302" name="sum" function_pipelined="false" function_ii="0">
      <loop_3 bb="3" ii="2" />
   </function_430302>
</hls_results>
```

## Limitations

- **Multi-source and OpenMP designs**: when more than one source file is given,
  or with `--openmp`, Bambu compiles through LTO and the pragma is currently
  ignored without any message.
- **Loops removed by LLVM**: a loop that LLVM fully unrolls or flattens before
  scheduling loses the pragma silently. Variable trip counts avoid this.
- **One pragma per scope**: two `loop_pipeline` pragmas in the same `{ }`
  block are rejected as a redefinition of `__pipeline_annot__`, the variable
  the pragma expands into.
- **Function pipelining**: Bambu disables `#pragma HLS pipeline` on a function
  that contains loops (`Disabled function pipelining` in the log); the
  `loop_pipeline` pragmas inside it are then handled as described above.

## Regression tests

`panda_regressions/hls/bambu_specific_test5` (`loop_pipeline*.c*`,
`tb_loop_pipeline.cpp` and the `loop_pipeline_*` entries of
`bambu_specific_test5_list`) covers each case above.
