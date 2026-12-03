#!/usr/bin/env bash
# Run a Ramulator CI suite inside a disposable ubuntu:24.04 container.
#
# Usage:
#   run-ramulator-ci.sh short|long FRESH_RESULTS_DIR
#   run-ramulator-ci.sh --cleanup short|long
#
# The long suite runs every benchmark suite of examples/ramulator-examples, or
# only the one named by RAMULATOR_LONG_SUITE (smoke, micro, openmp, gapbs,
# polybench or machsuite).
#
# Requires the Docker CLI and daemon access on the runner host. The workspace
# is copied into an anonymous volume instead of being bind mounted, so files
# created as root inside the container never reach the runner workspace.
#
# The EXIT trap removes the container, but a SIGKILL of the job skips it. Two
# safeguards bound such leaks: the container stops by itself after
# RAMULATOR_CONTAINER_LIFETIME seconds (default: the job timeout), and the
# workflow runs the --cleanup mode in an always() step.
#
# Compiler outputs (the Verilator models, and the Ramulator build for packages
# that do not ship Ramulator) are cached with ccache in the named Docker volume
# RAMULATOR_CCACHE_VOLUME (default: ramulator-ccache). The volume persists
# across jobs on the same Docker host only, so the first job on another host
# starts with an empty cache; it is never part of the runner workspace.
set -euo pipefail

label=org.panda-bambu.ramulator-ci
usage="Usage: $0 short|long FRESH_RESULTS_DIR | $0 --cleanup short|long"

check_suite()
{
   case "$1" in
      short|long) ;;
      *) echo "Unknown Ramulator suite: $1" >&2; exit 2 ;;
   esac
}

container_owner()
{
   # Unique per workflow job attempt, so cleanup never touches concurrent jobs.
   printf '%s-%s-%s-%s' "${GITHUB_RUN_ID:-local}" "${GITHUB_RUN_ATTEMPT:-0}" "${GITHUB_JOB:-manual}" "$1"
}

remove_containers()
{
   local ids
   ids=$(docker ps -aq "$@")
   if [[ -n "$ids" ]]; then
      # shellcheck disable=SC2086 # one container id per word
      docker rm -fv $ids >/dev/null
   fi
}

if [[ "${1:-}" == --cleanup ]]; then
   (( $# == 2 )) || { echo "$usage" >&2; exit 2; }
   check_suite "$2"
   remove_containers --filter "label=$label.owner=$(container_owner "$2")"
   exit 0
fi

(( $# == 2 )) || { echo "$usage" >&2; exit 2; }
suite=$1
check_suite "$suite"
results_dir=$2
case "$suite" in
   short) default_lifetime=7200 ;;
   long) default_lifetime=86400 ;;
esac
lifetime=${RAMULATOR_CONTAINER_LIFETIME:-$default_lifetime}
[[ $lifetime =~ ^[1-9][0-9]*$ ]] || { echo "Invalid container lifetime: $lifetime" >&2; exit 2; }
ccache_volume=${RAMULATOR_CCACHE_VOLUME:-ramulator-ccache}
# A path here would turn the volume into a bind mount of the host.
[[ $ccache_volume =~ ^[A-Za-z0-9][A-Za-z0-9_.-]*$ ]] ||
   { echo "Invalid ccache volume name: $ccache_volume" >&2; exit 2; }
mkdir -- "$results_dir"

# Containers of killed jobs stop when their lifetime expires; drop their volumes.
remove_containers --filter "label=$label" --filter status=exited

container=$(docker create --init --workdir /work --volume /work --volume "$ccache_volume:/ccache" \
   --label "$label=1" --label "$label.owner=$(container_owner "$suite")" \
   --env CCACHE_DIR=/ccache --env CCACHE_MAXSIZE=5G \
   --env RAMULATOR_BUILD_JOBS --env RAMULATOR_TEST_JOBS --env RAMULATOR_LONG_SUITE ubuntu:24.04 sleep "$lifetime")
trap 'docker rm -fv "$container" >/dev/null' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
docker start "$container" >/dev/null

tar -cf - . | docker exec -i "$container" tar --no-same-owner -xf -

# Scripts are passed with bash -c rather than on stdin: a child reading stdin
# (a debconf prompt, a simulator) would otherwise consume the rest of the script.
IFS= read -r -d '' benchmark_script <<'BENCHMARK' || true
exec </dev/null
export DEBIAN_FRONTEND=noninteractive
suite=$1
tools=(ca-certificates git curl wget xz-utils build-essential cmake python3 verilator gettext-base ccache)
if [[ "$suite" == long ]]; then
   tools+=(clang binutils bc)
fi
# Canonical's archive and security hosts time out from the runners at times, and
# the whole job then fails on apt. Fetch every pocket from the GARR mirror, on the
# runners' research network, and fall back to Canonical's archive, which also
# serves noble-security: apt's mirror method tries the next URI when one fails.
# Without a priority apt picks the first mirror at random (apt-transport-mirror(1));
# GARR gets priority 1, and Canonical, with none, is tried last.
# apt retries every file on a mirror before moving to the next one, so a mirror
# whose connections hang costs minutes per file: GARR is left out when it does not
# accept a connection, unless Canonical does not either.
garr=it.archive.ubuntu.com
canonical=archive.ubuntu.com
accepts_connections()
{
   timeout 10 bash -c "exec 3<>/dev/tcp/$1/80" 2>/dev/null
}
if accepts_connections "$garr" || ! accepts_connections "$canonical"; then
   printf 'http://%s/ubuntu/\tpriority:1\nhttp://%s/ubuntu/\n' "$garr" "$canonical"
else
   echo "$garr does not accept connections: using $canonical only" >&2
   printf 'http://%s/ubuntu/\n' "$canonical"
fi >/etc/apt/mirrors.list
cat >/etc/apt/sources.list.d/ubuntu.sources <<'SOURCES'
Types: deb
URIs: mirror+file:/etc/apt/mirrors.list
Suites: noble noble-updates noble-backports noble-security
Components: main universe restricted multiverse
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
SOURCES
printf 'Acquire::Retries "3";\nAcquire::http::Timeout "10";\n' >/etc/apt/apt.conf.d/80-ci-network
apt-get update
apt-get install --no-install-recommends -y "${tools[@]}"
# Compilers are found through PATH, where /usr/lib/ccache provides gcc and g++
# but not cc or c++, CMake's defaults: CC and CXX make CMake pick the wrappers
# too. No CMake launcher on top: ccache would then hash the /usr/lib/ccache
# wrapper instead of the real compiler and could reuse objects built by an
# older GCC. The stats log reports this job only, as concurrent jobs share the
# cache.
export PATH=/usr/lib/ccache:$PATH CC=gcc CXX=g++
export CCACHE_STATSLOG=/tmp/ccache-stats.log
trap 'ccache --show-log-stats || true' EXIT
if [[ "$suite" == short ]]; then
   python3 -B -m unittest discover -s panda_regressions/hls/bambu_ramulator -p test_runner.py -v
fi
source panda_dist/settings.sh
# Packages built with PANDA_BUILD_RAMULATOR ship the pinned Ramulator, which the
# installed MDPI Makefile uses by default; older packages need a local build.
if shipped_ramulator=$(bash .github/scripts/find-shipped-ramulator.sh "$PWD/panda_dist"); then
   echo "Using the Ramulator shipped with Bambu: $shipped_ramulator"
   # The benchmark collection requires an explicit installation prefix.
   if [[ "$suite" == long ]]; then
      export RAMULATOR2_DIR=$shipped_ramulator
   fi
else
   bash panda_regressions/hls/bambu_ramulator/prepare_ramulator.sh /work/ramulator-build
   export RAMULATOR2_DIR=/work/ramulator-build/install
fi
if [[ "$suite" == long ]]; then
   selection=(--all)
   if [[ -n "${RAMULATOR_LONG_SUITE:-}" ]]; then
      selection=(--suite "$RAMULATOR_LONG_SUITE")
   fi
   ./examples/ramulator-examples/run_tests.sh "${selection[@]}" --no-compare --tag full-ci \
      2>&1 | tee ramulator-long.log
   exit
fi

status=0
python3 -B panda_regressions/verilog/ramulator/run_tests.py \
   --bambu-prefix "$PWD/panda_dist" --out "$PWD/out_ramulator_rtl" \
   --junit "$PWD/out_ramulator_rtl/junit.xml" || status=$?
if (( status == 0 )); then
   # Per-case timeouts include the Verilator C++ build, which dominates on a
   # shared runner; --max-cycles is what bounds a hung simulation.
   python3 panda_regressions/hls/bambu_ramulator/run_tests.py \
      --bambu "$PWD/panda_dist/bin/bambu" --out "$PWD/out_ramulator_ci" -j "$RAMULATOR_TEST_JOBS" \
      --max-cycles 5000 --timeout 480 --hbm-max-cycles 30000 --hbm-timeout 1500 || status=$?
fi
if (( status == 0 )); then
   # Native board profiles plus discovery/probe calibration imports.
   python3 -B panda_regressions/hls/bambu_ramulator/run_profiles.py \
      --bambu "$PWD/panda_dist/bin/bambu" --out "$PWD/out_ramulator_profiles" --jobs 2 || status=$?
fi
# The cache suite is independent of the RTL and HLS results.
cache_status=0
python3 -B panda_regressions/hls/bambu_bus_cache/run_tests.py --ramulator \
   --bambu "$PWD/panda_dist/bin/bambu" --out "$PWD/out_ramulator_cache" --jobs "$RAMULATOR_TEST_JOBS" \
   --junit "$PWD/out_ramulator_cache/junit.xml" || cache_status=$?
if (( status != 0 )); then
   exit "$status"
fi
exit "$cache_status"
BENCHMARK

status=0
docker exec "$container" bash -eo pipefail -c "$benchmark_script" ramulator-benchmark "$suite" </dev/null ||
   status=$?

IFS= read -r -d '' reports_script <<'REPORTS' || true
exec </dev/null
{
   if [[ -d ramulator-build ]]; then
      find ramulator-build -maxdepth 1 -type f \( -name '*.log' -o -name provenance.json \) -print0
   fi
   if [[ "$1" == short ]]; then
      for output in out_ramulator_rtl out_ramulator_ci out_ramulator_cache; do
         if [[ -d "$output" ]]; then
            find "$output" -type f \( -name junit.xml -o -name 'summary.*' -o -name run.log \
               -o -name command.txt -o -name input.xml -o -name evidence.json \
               -o -name 'bambu_results*.xml' \) -print0
         fi
      done
      if [[ -d out_ramulator_profiles ]]; then
         find out_ramulator_profiles -type f \( -name junit.xml -o -name run.log -o -name command.txt \
            -o -path '*/memory-model/*' \) -print0
      fi
      if (( $2 != 0 )) && [[ -d out_ramulator_ci ]]; then
         find out_ramulator_ci -type f -name test.vcd -print0
      fi
   else
      if [[ -f ramulator-long.log ]]; then
         printf '%s\0' ramulator-long.log
      fi
      runs=examples/ramulator-examples/.runs
      if [[ -d "$runs" ]]; then
         find "$runs" -type f \( -name batch.json -o -name metadata.json -o -name summary.csv \
            -o -path '*/cases/*.json' -o -path '*/logs/*.gz' -o -path '*/logs/*.xml' \
            -o -path '*/config_snapshot/*' \( -name inputs.json -o -name bambu_flags.json \
               -o -name '*.yaml' -o -name '*.yml' \) \) -print0
      fi
   fi
} | tar -cf - --null -T -
REPORTS

# Export reports after a benchmark failure as well. The runner extracts
# them under its own account without restoring ownership from the container.
report_status=0
docker exec "$container" bash -eo pipefail -c "$reports_script" ramulator-reports "$suite" "$status" </dev/null |
   tar --no-same-owner --no-same-permissions -xf - -C "$results_dir" || report_status=$?

if (( report_status != 0 )); then
   echo "Failed to export Ramulator reports (status $report_status)." >&2
fi
if (( status != 0 )); then
   exit "$status"
fi
exit "$report_status"
