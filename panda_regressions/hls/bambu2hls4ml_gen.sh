#!/bin/bash
script_dir="$(dirname "$(readlink -e "$0")")"
OUT_DIR="out_bambu2hls4ml_gen"
# Set HLS4ML_VENV to reuse an existing venv instead of creating one here
VENV="${HLS4ML_VENV:-$PWD/hls4ml_venv}"
JUNIT_ARGS=()
SUMMARY=""
MODELS=()

# Anything that is not an option is a model name, no names means all models
for arg in "$@"; do
   case "$arg" in
      --junitdir=*) JUNIT_ARGS=("$arg") ;;
      --summary=*) SUMMARY="${arg#*=}" ;;
      -*) echo "Unknown option: $arg" >&2; exit 1 ;;
      *) MODELS+=("$arg") ;;
   esac
done

if [ ! -x "$VENV/bin/python" ]; then
   python3 -m venv "$VENV" || exit 1
fi
"$VENV/bin/python" -m pip install -q -r "$script_dir/bambu2hls4ml_gen/requirements.txt" || exit 1

"$VENV/bin/python" "$script_dir/bambu2hls4ml_gen/generate.py" -o "$OUT_DIR" "${JUNIT_ARGS[@]}" "${MODELS[@]}"
retval=$?

# Same perf.xml format as the mantis based jobs, so perf-check can compare it.
# Only the top level results, the ones under HLS_output have no benchmark name.
if [ -n "$SUMMARY" ]; then
   python3 "$script_dir/../../etc/scripts/spider.py" -o "$SUMMARY" "$OUT_DIR"/*/bambu_results.xml || exit 1
fi

exit $retval
