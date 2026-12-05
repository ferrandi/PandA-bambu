# OpenROAD ORFS Pinned Digest

This repository pins the OpenROAD-flow-scripts (ORFS) revision used by the Bambu OpenROAD backend (repo mode).
It also pins the default Docker image tag used to run the flow.

## Pinned ORFS Digest

- ORFS git commit digest (SHA-1): `58710a4b342a6f8b3e4b1a87b51def0e2121bcc6`
- Runtime override variable: `OPENROAD_ORFS_PINNED_DIGEST`
- Default Docker image: `openroad/orfs:26Q4-626-g58710a4b3`
- Runtime override variable: `OR_IMAGE`

## Backend Modes

The OpenROAD backend now supports two execution modes:

1. `image-only` mode (default when `OPENROAD_USE_DOCKER=1` and `OPENROAD_FLOW_DATA_INSTALLDIR` is unset)
2. `repo` mode (enabled when `OPENROAD_FLOW_DATA_INSTALLDIR` is set)

Notes:

- `image-only` mode uses ORFS files already present in the Docker image.
- `repo` mode uses `OPENROAD_FLOW_DATA_INSTALLDIR/flow` mounted into the container.
- Non-docker mode (`OPENROAD_USE_DOCKER=0`) requires `repo` mode.

## Why This Is Pinned

The Bambu OpenROAD backend is validated against a specific ORFS revision. Running with a different ORFS revision can break the flow because scripts, Tcl APIs, and metadata formats may change over time.

In `repo` mode, Bambu validates the checked-out ORFS commit against the pinned digest above.
In `image-only` mode, Bambu relies on the pinned Docker image and does not require a local ORFS clone.

If needed, you can override the digest (repo mode) with `OPENROAD_ORFS_PINNED_DIGEST` and/or the image with `OR_IMAGE`.

## Optional Module Retiming Controls

The Bambu OpenROAD backend forwards the ORFS synthesis variables
`SYNTH_KEEP_MODULES` and `SYNTH_RETIME_MODULES`.

By default, Bambu adds the following logical module names to both variables:

- `mul_node_FU`
- `widen_mul_node_FU`
- `ui_widen_mul_node_FU`
- `ui_mul_node_FU`

When the value is a simple whitespace-separated module list, Bambu first runs
the Yosys canonicalization step and resolves each logical name against
`1_1_yosys_canonicalize.rtlil`.

That means a user-facing name such as:

```bash
export SYNTH_KEEP_MODULES=mul_node_FU
export SYNTH_RETIME_MODULES=mul_node_FU
```

is translated to the exact elaborated Yosys module name actually present in the
design, for example `$paramod$...\\mul_node_FU`.

Behavior notes:

1. Default module names are optional matches: if one of the four module families
   is not present in a design, it is silently skipped.
2. User-supplied simple module names are required matches: if a requested module
   cannot be resolved, Bambu stops with an explicit error.
3. `SYNTH_KEEP_MODULES` and resolved `SYNTH_RETIME_MODULES` are passed to ORFS
   as lists of exact elaborated module names. A name resolves to the module
   itself (`\plain`) or to its parameterized versions, both
   `$paramod$<hash>\name` and `$paramod\name\P=value`. The pinned ORFS revision
   matches each entry as a glob pattern (Yosys `select` and Tcl `lsearch -glob`)
   against the module names as `select -list-mod` prints them, which omit the
   leading `\` of public identifiers. Bambu therefore drops that leading `\`,
   then escapes the glob metacharacters, including the `\` inside a
   `$paramod` name, so each entry still matches exactly one module.
   `panda_regressions/openroad/test_orfs_module_names.py` checks both forms; with
   `PANDA_TEST_ORFS_IMAGE` set it also runs the ORFS synthesis of a small design.
4. The pinned ORFS revision retimes every module of a `SYNTH_RETIME_MODULES`
   list itself. Bambu detects this in the image's `synth.tcl`; with an older
   ORFS revision (for example through `OR_IMAGE`) it falls back to exact names
   and a temporary `SYNTH_SCRIPT` override that retimes each selected module
   with `select -module`.
5. If you provide a more complex raw ORFS expression instead of a simple module
   list, Bambu forwards it unchanged and does not try to resolve names.

## Metrics-Only Runs

Bambu reads only the area, power and setup slack that ORFS reports in
`6_report`. Setting

```bash
export OPENROAD_METRICS_ONLY=1
```

makes the backend skip two steps that do not feed those metrics:

1. The static IR-drop analysis (`analyze_power_grid`) and its image in
   `6_report`: `config.mk` sets `PWR_NETS_VOLTAGES` and `GND_NETS_VOLTAGES` to
   empty values, which override the platform defaults.
2. The KLayout GDS merge: the flow stops at `6_report.log` instead of `finish`,
   so `6_final.gds` is not written.

The `metadata.json` then lacks only the `finish__design_powergrid__*` keys.
The default (`0`) runs the full flow. The CI OpenROAD benchmark jobs set it.

## Image Migration Note

The OpenROAD project replaced `openroad/flow-ubuntu22.04-builder` with `openroad/orfs` (see ORFS issue #2760 comment: <https://github.com/The-OpenROAD-Project/OpenROAD-flow-scripts/issues/2760#issuecomment-3214592060>).

The default pair above was validated with `examples/panda_bench_openroad.sh` on
nangate45 and asap7-TC. The previous pin was `openroad/orfs:v3.0-4639-ga2bb042b6`
(ORFS `a2bb042b6ea0811b4a63b6be41dcac5dc49e72f8`).

## Runtime Validation

At backend startup, Bambu checks:

`repo` mode checks:

1. `OPENROAD_FLOW_DATA_INSTALLDIR` is absolute and points to an existing ORFS directory.
2. The directory is a git clone of ORFS.
3. The checked-out commit is exactly the pinned digest above.
4. The ORFS working tree has no local tracked-file modifications.

If any check fails, Bambu stops and prints recovery instructions.

`image-only` mode does not perform ORFS git digest validation because ORFS files are consumed from the container image.

## Optional Digest Override (Repo Mode)

To override the default pinned digest:

```bash
export OPENROAD_ORFS_PINNED_DIGEST=<40-hex-commit-digest>
```

Example:

```bash
export OPENROAD_ORFS_PINNED_DIGEST=58710a4b342a6f8b3e4b1a87b51def0e2121bcc6
```

## Recovery Procedure (Repo Mode)

Use one of the following methods.

### A) Fresh clone at the pinned digest (recommended)

```bash
git clone --no-checkout --depth 1 https://github.com/The-OpenROAD-Project/OpenROAD-flow-scripts.git /path/to/OpenROAD-flow-scripts
git -C /path/to/OpenROAD-flow-scripts fetch --depth 1 origin 58710a4b342a6f8b3e4b1a87b51def0e2121bcc6
git -C /path/to/OpenROAD-flow-scripts checkout --detach 58710a4b342a6f8b3e4b1a87b51def0e2121bcc6
export OPENROAD_FLOW_DATA_INSTALLDIR=/path/to/OpenROAD-flow-scripts
```

### B) Convert an existing ORFS clone to the pinned digest

```bash
git -C "$OPENROAD_FLOW_DATA_INSTALLDIR" fetch --depth 1 origin 58710a4b342a6f8b3e4b1a87b51def0e2121bcc6
git -C "$OPENROAD_FLOW_DATA_INSTALLDIR" checkout --detach 58710a4b342a6f8b3e4b1a87b51def0e2121bcc6
git -C "$OPENROAD_FLOW_DATA_INSTALLDIR" reset --hard 58710a4b342a6f8b3e4b1a87b51def0e2121bcc6
```

## Quick Verification (Repo Mode)

```bash
git -C "$OPENROAD_FLOW_DATA_INSTALLDIR" rev-parse HEAD
git -C "$OPENROAD_FLOW_DATA_INSTALLDIR" status --porcelain --untracked-files=no
```

`rev-parse HEAD` must match the pinned digest and `status` must print nothing.
