# Loop pipelining

`#pragma HLS pipeline` written inside a loop body asks Bambu to pipeline that
loop: start a new iteration every *II* cycles (the initiation interval)
instead of waiting for the previous iteration to finish. Written at function
scope, the same pragma pipelines the function (see `--help` for function
pipelining); this page covers the loop form.

```c
int sum(const int in[32], int a, int n)
{
   int acc = 0;
   for(int i = 0; i < n; ++i)
   {
#pragma HLS pipeline II=2
      acc += in[i] * a + 3;
   }
   return acc;
}
```

## Syntax

```c
#pragma HLS pipeline          /* smallest II Bambu can find */
#pragma HLS pipeline II=N     /* exactly II=N, with N > 0 */
```

- `HLS`, `hls` and `bambu` are accepted as prefix; `II` is case-insensitive
  and spaces around `=` are allowed (`ii = 3`). `II=0` is the same as the bare
  pragma. Any other token, `style`, `off` and a second `II` included, is
  rejected with `Unexpected token` in the loop form.
- The pragma applies to the *innermost* loop whose body contains it; to
  pipeline the inner loop of a nest, put it in the inner loop's body. With
  clang 16 and later, when that loop is alone in the body of an outer loop
  without a pragma of its own (a perfect nest), the compiler may merge the two
  loops into one; the request then applies to the merged loop, which runs one
  iteration for each iteration of the inner loop.
- The loops nested in a pipelined loop, at any depth, are fully unrolled when
  their trip count is a compile-time constant and they carry no unroll pragma
  of their own; a loop pipeline pragma inside such a loop has no effect. A
  nested loop that remains is an error (see below).
- It may be anywhere directly in the braced body of the loop (usually its first
  line), or right before the single statement of an unbraced body. Inside a
  function, any other position is an error: the body of an `if`, `else` or
  `switch` (braced or not), a plain `{ }` block or a statement expression,
  even when it is inside a loop.

  ```c
  for(int i = 0; i < n; ++i)
  #pragma HLS pipeline II=2
     acc += in[i] * a + 3;
  ```

  `for`, `while`, `do` and range-based `for` are supported.

## What the pragma changes

Without any pragma, Bambu already tries to pipeline every innermost loop whose
body is a single basic block after if-conversion. It searches the smallest II
and, when none works, silently schedules the loop without pipelining.

The pragma turns this into a requirement:

| | II chosen | when pipelining fails |
|---|---|---|
| no pragma | smallest feasible II | silent fallback to a non-pipelined schedule |
| `pipeline` | smallest feasible II | error |
| `pipeline II=N` | exactly N | error |

## Errors and warnings

The pragma is rejected with an error when the conditions below hold. The
errors found after parsing (duplicate pragmas, loop not found) report the
file and line of the pragma.


| message | cause | fix |
|---|---|---|
| `#pragma HLS pipeline must be at function scope or directly inside a loop body` | the pragma is in the body of an `if`/`else`/`switch` (braced or not, inside a loop or not), in a plain `{ }` block, in a lambda, or in a loop of a member function defined inside its class (see Limitations) | move it directly into the loop body, or to the function body for function pipelining |
| `Multiple #pragma HLS pipeline for the same loop` | two `pipeline` pragmas in the body of the same loop | keep one |
| `Loop pipelining initiation interval must be a decimal integer` | `II=` followed by a non-decimal number (e.g. `2.5`, `0x2`, `2u`) | write II in decimal |
| `Loop pipelining … requested by the user for loop (BBx) not possible: the loop contains nested loops that could not be fully unrolled (variable trip count or unroll pragma of their own)` | a loop nested in the pipelined loop has a trip count that is not a compile-time constant, or an unroll pragma of its own (e.g. `#pragma clang loop unroll(disable)`) | make the trip count constant, remove the unroll pragma, or put the pragma in the innermost loop |
| `… not possible: the nested loop (BBy) has the same request. Either the compiler turned the loop into a loop nest …; or the same pragma is in a nested loop that could not be fully unrolled …` | a loop nested in the pipelined loop carries the same request. Either the source loop has no nested loop, but an iteration can end on more than one path (for example a counter updated in both branches of an `if`), so the compiler split the loop into a nest and the request went to both loops; or the same pragma is also in a nested loop whose trip count is not a compile-time constant. The IR cannot tell the two apart | for a split loop, update the counters so that every iteration ends on the same path, for example with `?:` instead of `if`/`else`; otherwise as in the row above |
| `… not possible: the loop is irreducible` | the loop has more than one entry (e.g. a `goto` into its body) | restructure it as a loop with a single entry |
| `… not possible: the loop body has N basic blocks` | the body keeps control flow Bambu cannot if-convert (e.g. `break`, conditional calls to non-inlined functions) | simplify the body or let the callee be inlined |
| `Loop pipelining with II=N requested by the user for loop (BBx) not possible: the II must be a multiple of M because the loop calls f (pipelined with II=M, which the loop cannot stall: reason), not N` | the loop body calls a function pipelined with II=M that the loop cannot stall, and N is not a multiple of M (see Calls of pipelined functions) | use a multiple of M, or remove the reason |
| `Loop pipelining with II=N requested by the user for loop (BBx) not possible: the loop can wait while a call of f (pipelined with II=M, which the loop cannot stall: reason) is running, which would put the calls out of phase` | in the schedule with II=N an operation of unbounded latency starts while a call of a function that the loop cannot stall is running (see Calls of pipelined functions); without a pragma that II is skipped | change the II, or move the operation so that it does not overlap the calls |
| `Loop pipelining with II=N requested by the user for loop (BBx) not possible: minII=M` | N is below the minimum II imposed by resources, multi-cycle operations or loop-carried dependencies | use `II>=M` |
| `Loop pipelining with II=N requested by the user for loop (BBx) is not faster than the non-pipelined schedule (maxII=M)` | N is not shorter than the non-pipelined iteration: the hardware would be no faster than without the pragma | use `II<M` or the bare pragma |
| `Loop pipelining with II=N requested by the user for loop (BBx) not possible` | no schedule with exactly II=N was found | try a larger II or the bare pragma |
| `Loop pipelining not possible for loop (BBx)` | bare pragma, no II in `[minII, maxII)` could be scheduled | remove the pragma or simplify the body |
| `… not possible: loop pipelining is not supported with --discrepancy` | `--discrepancy` is given | remove the pragma or the option |

The pragma is ignored with a warning when a tool option excludes that loop:

- `… ignored: the loop is not in LP-BB-list` (`--bambu-parameter=LP-BB-list=…`)

When pipelining cannot beat the non-pipelined schedule (`minII >= maxII`), the
loop keeps that schedule and a warning says the pragma is useless:
`Useless loop pipelining requested by the user for loop (BBx): minII=X >= maxII=Y, the loop is not pipelined`.

## Calls of pipelined functions

A function pipelined with II=M (`#pragma HLS pipeline II=M` at function scope)
takes a new call every M cycles: its controller runs the stages in a cycle of M
states and accepts a start only in the first one. Two of its calls that run at
the same time must therefore start a multiple of M cycles apart:

- outside pipelined loops, a call is delayed to the next cycle in phase with the
  calls of the same function that are still running;
- a loop pipelined with an II that is a multiple of M calls the function as it
  is;
- a loop that can wait for an operation of unbounded latency (a call of a
  function whose latency is not fixed, a channel access) while a call is
  running stalls the function during the waits: otherwise the calls in the
  pipeline would go on during the wait, and the next call would start out of
  phase. A wait that always falls when no call is running needs no stall;
- a loop pipelined with an II=N that is not a multiple of M stalls the function:
  out of every N cycles, the function runs k·M of them (k = ⌊N/M⌋), starting
  with each call, and is frozen in the other N−k·M. A call whose latency is L
  cycles then takes ⌊(L−1)/(k·M)⌋·N + (L−1) mod (k·M) + 1 cycles.

A function gets the stall input only when a loop needs it: when the schedule
found for a loop freezes a running call (an II that is not a multiple of M, or a
wait while a call runs), the function is synthesized again with a `stall_port`
input, and then the loop. The log reports it:

```
      II=4 solution found for loop (BB9)
      The loop (BB9) stalls fp_kernel (pipelined with II=3) for 1 cycles out of every 4
      fp_kernel is synthesized again with a stall input
```

A stall freezes the state and the stages of the function and suppresses its
register writes, memory requests and starts; its stallable units stall with it,
and the results of its pipelined units that can arrive while it is frozen are
kept until it consumes them. The callers tell the function before which steps of
a call they can freeze it, and only the results of the operations that run
across one of those steps are kept, each in a single register when its latency
does not exceed M. These costs are paid only by a function that a loop stalls. Without a pragma, or with the bare pragma, the scheduler tries the II
values in increasing order, so it stalls a function only when no multiple of M
below the chosen II can be scheduled.

The loop cannot stall the function in a pattern, and only multiples of M are
possible (an explicit `II=N` that is not a multiple is an error), when it calls
the function more than once per iteration. The loop cannot stall the function at
all, and an II whose schedule has a wait while a call runs is rejected (with a
pragma it is an error; without one, larger II values are tried and the loop may
stay not pipelined), when:

- the caller is itself a pipelined function;
- the function waits for operations of unbounded latency, calls other functions
  synthesized by bambu, or uses a multi-cycle unit with a start port that cannot
  be stalled.

The operands of a call are held for the M cycles in which the function reads
them, so a call may start in any cycle of a stage of the loop.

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

- **Loops removed by LLVM**: a loop that LLVM fully unrolls before scheduling
  loses the pragma silently. Variable trip counts avoid this.
- **Member functions defined inside their class**: the loop form is rejected
  there (`must be at function scope or directly inside a loop body`); define the
  member function outside the class.
- **Function pipelining**: the loops of a function pipelined at function scope
  are fully unrolled when their trip count is a compile-time constant and they
  carry no unroll pragma of their own; a loop pipeline pragma inside such a loop
  has no effect. A loop that remains disables function pipelining (`Disabled
  function pipelining` warning), and its loop pipeline pragma is honored.
- **clang 8 and older**: a function-scope pragma right after a loop whose last
  statement comes from a macro expansion is taken as a loop pragma.
  **clang 4 and 5**: the same happens for a function-scope pragma right after
  a loop with an unbraced body. In both cases compilation stops with
  `Cannot bind pipeline annotation to loop`; move the pragma to the top of
  the function body.
  **clang 8 and older, C89/gnu89 only**: a pragma in the unbraced body of an
  `if` that is itself the unbraced body of a loop (`for(...) if(c)`) is taken
  as a loop pragma instead of being rejected; brace the loop body.

## Implementation notes

The pragma goes through three stages:

1. **Front-end** (`PipelineHLSPragmaHandler` in
   `etc/clang_plugin/plugin_ASTAnalyzer.cpp`): decides whether the pragma is a
   loop or a function pragma and, for a loop, injects tokens that leave an
   annotation in the IR. Once the function is parsed, every loop nested in a
   pipelined loop gets the hint of `#pragma clang loop unroll(full)` unless it
   has an unroll request of its own, as for function pipelining; the LLVM
   unroller then replicates the nested loops whose trip count is constant. This
   is done on the AST because `-fno-unroll-loops`, which Bambu passes, marks
   every other loop with `llvm.loop.unroll.disable`, and in the IR that mark
   cannot be told from a user's `#pragma clang loop unroll(disable)`.
2. **LLVM** (`etc/clang_plugin/plugin_loopPipelineBambu.cpp`, at the start of
   the optimization pipeline): binds each annotation to the innermost loop
   containing it as `bambu.pipeline` / `bambu.pipeline.ii` loop metadata and
   removes it. The loop flattening run by `plugin_dumpBambuIrSSA.cpp`
   (`PipelineKeepingLoopFlattenPass`) moves the metadata of an inner loop it
   merges to the merged loop, since `LoopFlattenPass` drops it.
3. **Bambu**: `dumpBambuIr` writes the metadata as `pipeline_II` on the blocks
   of the loop, and the scheduler (`parametric_list_based`) honours it. When
   the compiler splits a loop into a nest, both loops carry the same metadata:
   the scheduler reports a nested loop with the request of the outer one on
   the outer loop and names both possible causes, the split and the same
   pragma written in a nested loop: the two give the same IR.

The design decisions of the front-end stage:

- **One spelling, the meaning set by the position.** As in other HLS flows,
  `pipeline` at function scope pipelines the function and inside a loop body
  pipelines the loop. The decision depends on where the pragma sits in the
  AST; a Clang plugin cannot add statements to the parser, so Bambu takes it in
  the pragma handler.
- **The decision is taken while the pragma is read.** The loop form has to
  inject tokens, so `HandlePragma` decides from Sema's scope stack
  (`Sema::getCurScope()`) and from the token before the pragma. `Classify()`
  returns one of four positions:
  - *unbraced loop body*: the token before is `do`, the `)` of a
    `for(...)`/`while(...)` header (the current scope is the loop scope), or
    the `else` injected by a previous pragma;
  - *braced loop body*: the innermost block scope is a block whose parent is a
    loop scope. Clang pushes the C99 inner scope of a loop body only when the
    body is unbraced, so a braced body is a block directly under the loop
    scope;
  - *function*: the innermost block scope is the function body, or the pragma
    is at class or file scope. This goes back to the generic parsing and
    reaches `operator()`, which checks that the pragma is at function scope;
  - *invalid*, reported right away: anything else inside a function. That is
    the `)` of an `if(...)`/`switch(...)` header, a user `else` (both checked
    by token, because in C89 `if` pushes no scope of its own: from clang 9 the
    token watcher also records the token before each `(`, so a `)` counts as a
    loop header only when that token is `for` or `while`), a current scope
    that is not a block (the unbraced body of an `if`/`else`/`switch`), or a
    block whose parent is not a loop (`if`/`else`/`switch` body, plain `{ }`,
    statement expression).
- **The parser reads one token ahead.** The pragma handler runs while the
  parser consumes the token just *before* the pragma, so it sees the scopes of
  that token. The parser pops a scope only after it has read the token that
  follows the construct, and here that token is the pragma. A `{` belongs to
  its block, which is the right answer. A `}` or a `;` that *ends* a construct
  still has that construct's scopes on the stack, so `Classify()` skips them:
  - after `}`, the block it closes is still current. So are the statements
    that end with it: the `for` scope in the example below, an `if` around
    the loop, and so on. `Classify()` moves to the parent of the block, then
    up to the closest block scope:

    ```c
    for(int i = 0; i < n; ++i)
    {
       acc += in[i];
    }                          // for scope and body block still on the stack
    #pragma HLS pipeline       // function scope, not the loop
    ```

  - after `;`, the statements that end with it are still current. For an
    unbraced loop body these are the `for` scope and the C99 inner body scope.
    `Classify()` moves up to the closest block scope:

    ```c
    for(int i = 0; i < n; ++i)
       acc += in[i];           // for scope and body scope still on the stack
    #pragma HLS pipeline       // function scope, not the loop
    ```

    Inside a braced block a `;` changes nothing: the current scope already
    is the block.

  Without these two adjustments, both pragmas above would be taken as loop
  pragmas. Their annotation would land after the loop, and compilation would
  stop with `Cannot bind pipeline annotation to loop`.
  `loop_pipeline_function_after_brace` and `loop_pipeline_function_after_semi`
  check both cases.
- **The previous token.** From clang 9 the token watcher
  (`Preprocessor::setTokenWatcher`) records the last token given to the
  parser, macro expansions included. Before clang 9 there is no watcher: the
  parser registers itself as the preprocessor's code-completion handler, and
  its public `getEndOfPreviousToken()` locates the previous token in the
  source, which is then re-lexed. For a token that comes from a macro
  expansion this gives the macro name, hence the limitation above.
- **One expansion, plus `else` for an unbraced loop body.** In a braced body the
  pragma becomes `if(__builtin_annotation(0, "pipeline;II=N")) {}` (`{}` and
  not `;`, which would trigger `-Wempty-body`). Right after `for(...)`,
  `while(...)` or `do`, that statement would become the whole loop body and
  push the user's statement out of the loop, so an `else` is appended: the
  next statement becomes the `else` branch and the loop body is still a single
  statement. The `else` cannot be appended in a braced body, where a
  declaration or the closing `}` may follow the pragma.
  - The `else` is part of the expansion so that an `else` the user writes after
    the loop keeps binding to the user's `if` (`if(c) for(...) stmt; else ...`).
  - It is an `if` and not a `switch`, so that a `break` in the statement still
    exits the loop.
  - A closing `}` after the next statement cannot be injected, so the
    statement cannot be wrapped in braces.
- **Folding the expansion.** `__builtin_annotation` becomes `llvm.annotation`,
  which returns its first operand. The LLVM plugin replaces the call with that
  operand (0) before erasing it, so the injected branch folds and the loop body
  goes back to a single basic block. A second pragma on the same loop is
  rejected there, when the loop already has `bambu.pipeline` metadata; on an
  unbraced body it follows the injected `else` and is recognised by its
  location.
- **Calls of pipelined functions.** The caller holds the operands of every
  bounded unit with an initiation time above 1 (`INPUT_HOLD` cells, bound in
  `mux_connection_binding`), so the loop branch may close a stage while such a
  unit is still in its initiation window (`check_if_is_live_in_next_cycle` with
  `skip_held_windows`); the start of an operation of unbounded latency still
  waits for the end of the window. For a function pipelined by bambu (a unit of
  the work library with an initiation time M above 1)
  `parametric_list_based` also keeps the phase: in a
  pipelined loop it tries only multiples of M and gives every call of the
  function the same start cycle modulo M; elsewhere it forbids a start at a
  cycle that is not a multiple of M after a call of the same function that is
  still running. The latency of such a function is a multiple of M, so it is back
  in its first state when the call ends.
- **Stalled pipelined functions.** When `parametric_list_based` schedules a
  pipelined loop with an II that is not a multiple of the II of a called
  function, it stretches the latency of the call (`StalledCycles`). Once a
  schedule is found, `FreezeSteps` computes for each call the steps before which
  the loop freezes it: the multiples of k·M of the pattern, and, for each
  operation of unbounded latency, the step the calls in the pipeline have reached
  when the loop enters the wait state after it. A call with no such step needs
  no stall; a call of a function that cannot be stalled with such a step makes
  the II infeasible. Otherwise the call is recorded in the schedule
  (`AddStalledPipelinedCall`, for a pattern) and the steps are sent to the
  function (`FunctionBehavior::request_pipeline_stall_port`); outside loop
  pipelining the waits add their steps for a function that has a stall input.
  New steps bump the HLS version of the function and invalidate its `ALLOCATION`
  step, so the function and then its callers are synthesized again. With the
  stall input, `fsm_controller` adds `stall_port` to the controller and two
  fields to the stage table (the output that stalls the stallable units, and the
  outputs that a stall forces to zero), the Verilog and VHDL writers hold
  `present_state` and `present_stages` while it is high, and
  `mux_connection_binding` binds a timed capture to every pipelined result whose
  operation starts before one of those steps and ends at it or after it (steps
  of the controller, so registered inputs are taken into account), with a
  capacity of ⌈latency/M⌉ results. In the caller, `mux_connection_binding` drives the stall input of a
  unit stalled in a pattern with a selector of the unit, active in the states of
  the loop whose step, counted from the start of the call modulo the loop II, is
  at least k·M (`FSMInfo::stateData::lpStep`), and in the wait states; the other
  stallable units stall in the wait states.
- **Scope flags before clang 6.** Clang 4 and 5 have no `CompoundStmtScope`,
  and the scope of an unbraced C99 loop body has the same flags as a block,
  hence the clang 4/5 limitation above.

## Regression tests

`panda_regressions/hls/bambu_specific_test5` covers each case above, with
the `loop_pipeline_*` entries of `bambu_specific_test5_list`. Each source
groups one aspect, and each case is selected with `-DLP_<variant>`:

| file | covers | testbench |
|---|---|---|
| `loop_pipeline_syntax.cpp` | pragma syntax and II value | `tb_loop_pipeline_sum.cpp` |
| `loop_pipeline_unbraced.cpp` | unbraced `for`, `while`, `do`, range-based `for`, dangling `else` | `tb_loop_pipeline_sum.cpp` |
| `loop_pipeline_position.cpp` | function vs loop pragma, rejected positions | `tb_loop_pipeline_sum.cpp` |
| `loop_pipeline_binding.cpp` | innermost loop, two loops, outer loop with nested loops unrolled or not, the same request on an outer and a nested loop, perfect nest merged into one loop, loop split into a nest by the compiler, duplicate pragmas | `tb_loop_pipeline_binding.cpp` |
| `loop_pipeline_scheduling.cpp` | scheduler errors, the useless-request and LP-BB-list warnings | `tb_loop_pipeline_sum.cpp`, inline values for `lp_short` |
| `loop_pipeline_pipelined_callee.cpp` | calls of a function pipelined with II=3: loop II chosen by bambu, II=6, two calls per iteration, straight-line calls, II=4, 5 and 7 with the function stalled, a loop that stalls it next to one that does not, II=7 with the function stalled chosen by bambu, II=7 with two calls per iteration rejected, a loop that waits for a call of unbounded latency with the function stalled during the waits (II=6, II=4, without pragma, two calls per iteration, a wait in the middle of a stage), a wait after the call that needs no stall, II=4 with registered inputs | `tb_loop_pipeline_callee.cpp` |
