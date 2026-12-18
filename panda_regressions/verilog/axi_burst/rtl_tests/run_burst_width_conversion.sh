#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
ROOT=$(realpath "$SCRIPT_DIR/../../../../")
source "$SCRIPT_DIR/modelsim_helpers.sh"

if (($# != 1)) || [[ -e $1 || -L $1 ]]; then
    echo "usage: $0 fresh-output-directory" >&2
    exit 2
fi

out=$(realpath -m "$1")
mkdir -p "$out/tmp"
export TMPDIR="$out/tmp" TMP="$out/tmp" TEMP="$out/tmp"
modelsim_resolve
python3 -B "$SCRIPT_DIR/extract_write_engine.py" --xml "$ROOT/etc/libtech/NC_AXI_IPs.xml" \
    --target MinimalAXI4MasterPipelined --out "$out/reader.sv"
python3 -B "$SCRIPT_DIR/extract_write_engine.py" --xml "$ROOT/etc/libtech/NC_AXI_IPs.xml" \
    --target MinimalAXI4MasterPipelinedWrite --without-dependencies --out "$out/writer.sv"
top=tb_burst_width_conversion
modelsim_compile "$out/build" "$top" "$out/reader.sv" "$out/writer.sv" "$SCRIPT_DIR/$top.sv"
for profile in 32:32:1:3:4 64:32:1:3:4 128:32:1:3:4 128:32:0:3:4 128:32:1:1:1 128:32:0:1:1 \
    512:32:1:3:4 128:16:1:3:4 1024:8:1:3:4; do
    IFS=: read -r axi word fast burst fifo <<<"$profile"
    log="$out/width-$axi-$word-$fast-$burst-$fifo.log"
    marker="AXI_BURST_WIDTH_CONVERSION PASS word=$word axi=$axi fast=$fast max_burst=$burst fifo=$fifo"
    if ! modelsim_run "$out/build" "$top" "$log" 60 "-gAXI_BITS=$axi" "-gWORD_BITS=$word" \
        "-gFAST_STORE_ACK=$fast" "-gMAX_BURST=$burst" "-gFIFO_DEPTH=$fifo" --; then
        cat "$log" >&2
        exit 1
    fi
    modelsim_normalize_log "$log" "$log.normalized"
    if ! grep -Fx "$marker" "$log.normalized" || grep -Eq '^\*\* (Fatal|Error):' "$log.normalized"; then
        cat "$log.normalized" >&2
        exit 1
    fi
done
