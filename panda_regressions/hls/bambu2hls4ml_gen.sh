#!/bin/bash
script_dir="$(dirname "$(readlink -e "$0")")"
test_dir="$script_dir/bambu2hls4ml_gen"
OUT_DIR="out_bambu2hls4ml_gen"
# Set HLS4ML_VENV to reuse an existing venv instead of creating one here
VENV="${HLS4ML_VENV:-$PWD/hls4ml_venv}"
PYTEST_ARGS=()
SUMMARY=""

# --junitdir and --summary as in the mantis based scripts, anything else goes to pytest (-k conv1d, ...)
for arg in "$@"; do
   case "$arg" in
      --junitdir=*) PYTEST_ARGS+=("--junitxml=${arg#*=}/test_report.xml") ;;
      --summary=*) SUMMARY="${arg#*=}" ;;
      *) PYTEST_ARGS+=("$arg") ;;
   esac
done

if [ ! -x "$VENV/bin/python" ]; then
   python3 -m venv "$VENV" || exit 1
fi
"$VENV/bin/python" -m pip install -q -r "$test_dir/requirements.txt" || exit 1

"$VENV/bin/python" -m pytest "$test_dir" --rootdir="$test_dir" -p no:cacheprovider -p no:warnings --outdir="$OUT_DIR" \
   --show-capture=no -rN --durations=0 \
   --cov=hls4ml --cov-config="$test_dir/.coveragerc" --cov-report=term \
   --cov-report=xml:"$OUT_DIR/coverage.xml" "${PYTEST_ARGS[@]}"
retval=$?

# Same perf.xml format as the mantis based jobs, so perf-check can compare it.
# Only the top level results, the ones under HLS_output have no benchmark name.
if [ -n "$SUMMARY" ]; then
   python3 "$script_dir/../../etc/scripts/spider.py" -o "$SUMMARY" "$OUT_DIR"/*/bambu_results.xml
fi

exit $retval
