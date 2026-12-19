# Ramulator configuration and calibration

Bambu co-simulates external memory with Ramulator 2.1 when `--enable-ramulator`
is given. Three options select the memory model and the transport delays that
the generated testbench adds around it. All three require `--enable-ramulator`.

Without any of them the requested duration of each transport delay defaults
to one accelerator period. The MDPI driver picks its YAML from `RAMULATOR2_CONFIG`,
then `./ramulator2_config.yaml`, then the installed `configs/default_ddr4.yaml`.

## Options

The installed library is `<prefix>/share/panda/libmdpi` (`etc/libmdpi` in the
source tree). Board templates are native Ramulator YAML under `configs/boards/`;
configuration and calibration records are XML under `calibrations/<board>/`
(schema: `calibrations/ramulator_configuration.xsd`).

`--ramulator-profile=<board-id|file.yaml>`
: Selects the native Ramulator board template. A board ID (`alveo-u250`,
  `alveo-u280`, `alveo-u55c`) loads `configs/boards/<board-id>.yaml` and, unless
  `--ramulator-calibration` is given, the board's `calibrations/<board-id>/default.xml`.
  A path with an extension is used as the template directly.

`--ramulator-calibration=<configuration-id|file.xml>`
: Selects one configuration record. An ID loads
  `calibrations/<profile>/<configuration-id>.xml` and needs `--ramulator-profile`.
  An XML file may name its board through its `profile` attribute or
  `identity/@board_model`; it is rejected if it belongs to another board than the
  selected profile.

`--ramulator-import=<file.yaml|file.xml>`
: Imports measured data for this run only. Repeat it to give both kinds; at
  most one of each is accepted.
  - A discovery YAML (`.yaml`/`.yml`) is merged into the board template: maps
    merge key by key, other values replace the template's.
  - A probe XML (`.xml`) is overlaid on the selected record (see
    [Overlay rules](#overlay-rules)). Without a profile, its board selects one.

The installed library is never modified. Each run writes its resolved model to
`<output-directory>/memory-model/`:

- `ramulator2_config.yaml`: the YAML the driver loads. The generated MDPI wrapper
  passes this path explicitly, so `RAMULATOR2_CONFIG` cannot replace it.
- `resolved-memory-model.xml`: the merged record plus a `<resolved>` report with
  the final status, the model digest, the selection key, every delay in ns, fs
  and DRAM ticks, the transport period in fs, and the input sources.
- `ramulator2_config.canonical`: the canonical text the digest is computed from.

Bambu also prints one `[Ramulator] configuration=...` line with the four transport
durations in femtoseconds and the status.

## Record format

```xml
<ramulator_configuration schema_version="1" status="calibrated" profile="alveo-u55c">
  <ramulator_model sha256="<64 lowercase hex digits>"/>
  <identity board_model="alveo-u55c" fpga_speed_grade="..." dram_model="..."
            dram_speed_grade="..." configuration_id="measured"/>
  <clocks_hz accelerator="100000000" axi_frontend="100000000" dram="1000000000"/>
  <delay_ns read_forward="12.5" write_forward="20" read_return="30" write_return="40"/>
  <hbm_switch enabled="false" read_correction_ns="0" write_correction_ns="0"/>
  <controller_configuration>...</controller_configuration>
  <ramulator><set path="/memory_system/controllers/0/read_buffer_size" value="8"/></ramulator>
  <provenance><note>...</note></provenance>
</ramulator_configuration>
```

- `ramulator_model/@sha256` binds the record to one resolved Ramulator model: the
  SHA-256 of its canonical form (`bambu-ramulator-yaml-v1`: map keys sorted,
  sequence order and scalar spelling kept, comments and formatting ignored).
  Copy it from the `<resolved>` report of a run with the same model.
- `ramulator/set` changes an existing scalar of the resolved YAML. DRAM paths
  (`.../dram/...`) are refused: DRAM changes need a complete discovery YAML with
  their timing. `clock_ratio` overrides must be `1` and `/frontend/impl` must
  stay `External`, because MDPI owns the clock and the request source.
- `clocks_hz/@accelerator`, when present, must match `--clock-period`.
  `clocks_hz/@dram` must match the model's `tCK` within its picosecond
  representation.

## Status

| Status | Meaning |
| --- | --- |
| `calibrated` | The delays were measured for exactly this model, clocks and controller configuration. |
| `experimental` | The delays are estimates (the default for a record without `status`). |
| `draft` | Work in progress; resolved as `experimental`. |
| `not_validated` | The record's model digest differs from the model actually resolved. |

A record can be `calibrated` only if it has the model digest, all four delays,
a complete identity (no empty or `unknown` field), a non-empty
`controller_configuration`, and all three clocks. Otherwise it is rejected.

The resolver lowers the status, and keeps the given delays as estimates, when:

- the final model digest differs from the record's: `not_validated`, with a
  warning naming both digests;
- a discovery YAML changes the selected model and no calibrated probe with all
  four delays comes with it: `experimental`;
- a probe overlay changes `ramulator/set` overrides without `status="calibrated"`:
  `experimental`;
- a probe overlay changes an effective delay without `status="calibrated"`:
  `experimental`. The effective delay is the `delay_ns` value plus the HBM switch
  correction when the switch is enabled, so enabling the switch with a non-zero
  correction counts as a change. Rewriting a value with a numerically equal one
  (`12.5` and `12.50`, or a correction on a disabled switch) keeps the status.

The last two rules lower only a status the overlay leaves `calibrated`: a probe
that declares its own lower status (`not_validated`, `experimental` or `draft`)
keeps it.

### Overlay rules

A probe XML is merged into the selected record: attributes replace the record's,
scalar sections merge attribute by attribute, and `controller_configuration`,
`ramulator` and `provenance` replace the whole section. Probe identity fields
must not contradict the record's; empty or `unknown` fields can be filled in, and
`configuration_id` can change unless the record is calibrated. On a calibrated
record:

- a changed `controller_configuration` needs a complete probe: all four delays
  and all three clocks;
- a changed `clocks_hz/@axi_frontend` (compared numerically) needs a complete
  probe with `status="calibrated"`, all four delays and the accelerator and
  DRAM clocks;
- a probe with `status="calibrated"` must carry its own model digest.

## Timing contract

Each of the four delays is quantized to DRAM ticks by rounding up:
`ticks = ceil(delay_fs / dram_period_fs)`. Corrections are summed in decimal
before rounding, and an unset duration defaults to one accelerator period.
The `READ_FORWARD_FS`, `WRITE_FORWARD_FS`, `READ_RETURN_FS` and `WRITE_RETURN_FS`
parameters carry the requested durations. At runtime the testbench reads the
loaded model's `tCK` from MDPI and runs its memory scheduler at that period,
including on legacy runs that select their YAML at runtime.

- Forward delay starts at the accelerator edge that accepts the request.
  The first eligible submission is the next available DRAM tick at or after
  the deadline. AXI write data waits for both the address and data deadlines.
- Read return delay starts on the DRAM tick that collects the read result.
  Write return delay starts on the DRAM tick that accepts the final write data
  into the memory model. A zero return delay allows publication on that tick.
- The accelerator samples the response on its next rising edge with ready
  asserted. A response published on a coincident DRAM tick is visible after
  the edge. Valid and payload are held until the accelerator accepts them.

For example, a 27 ns delay is 11 DRAM ticks at a 2.5 ns `tCK`. An isolated
response becomes visible 27.5 ns after the DRAM tick that made it available,
even when the accelerator clock period is 10 ns.

Requests reach Ramulator in native transactions of the memory's transaction
size (for example 32 bytes for HBM2 on the U55C); a request that crosses a
native boundary is split. The AXI model sends only the bytes each beat carries:
a read beat requests the bytes from its address to the next `2^ARSIZE`
boundary (all `2^ARSIZE` bytes when the address is aligned, fewer for an
unaligned first beat) and returns them in their AXI byte lanes; a write beat
sends each contiguous run of `WSTRB` bytes. A 4-byte beat on a 512-bit bus
therefore costs one native transaction, not a full-width access, and an
unaligned beat never reads bytes outside its own lanes.
