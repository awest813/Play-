#!/usr/bin/env bash
# Runs every libFuzzer target for a fixed time, several at once.
#
# Usage: tools/Fuzz/RunFuzzers.sh <build dir> <seconds per target> <work dir> [target...]
#
#   build dir   a build configured with the "fuzz" preset
#               (for example build_cmake/build/fuzz)
#   work dir    where each target's growing corpus, crash inputs and log go:
#               <work dir>/corpus/<target>, <work dir>/artifacts/<target>,
#               <work dir>/<target>.log. Keep it between runs to build on
#               earlier corpora.
#   target      fuzz target names without the "fuzz_" prefix. Default: all.
#
# The committed corpus in tests/fuzz/<target> is read but never written.
# Exits with 1 if any target found a crash, leak, timeout or out-of-memory.
# FUZZ_JOBS sets how many targets run at once (default: number of CPUs).

set -euo pipefail

if [ $# -lt 3 ]; then
	sed -n '2,17p' "$0" | sed 's/^# \{0,1\}//'
	exit 2
fi

BUILD_DIR=$(cd "$1" && pwd)
SECONDS_PER_TARGET=$2
WORK_DIR=$3
shift 3

SOURCE_DIR=$(cd "$(dirname "$0")/../.." && pwd)
FUZZ_BIN_DIR="$BUILD_DIR/tools/Fuzz"
TARGETS=("$@")
if [ ${#TARGETS[@]} -eq 0 ]; then
	TARGETS=(chd cso cuesheet elf isz mds opticalmedia save)
fi

mkdir -p "$WORK_DIR"
WORK_DIR=$(cd "$WORK_DIR" && pwd)

for target in "${TARGETS[@]}"; do
	if [ ! -x "$FUZZ_BIN_DIR/fuzz_$target" ]; then
		echo "Missing $FUZZ_BIN_DIR/fuzz_$target. Build with the \"fuzz\" preset first." >&2
		exit 2
	fi
	mkdir -p "$WORK_DIR/corpus/$target" "$WORK_DIR/artifacts/$target"
done

run_target() {
	local target=$1
	# The exit code is ignored here: a finding is detected from the artifact
	# directory below, which also catches findings from earlier, interrupted runs.
	ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
		"$FUZZ_BIN_DIR/fuzz_$target" \
		-max_total_time="$SECONDS_PER_TARGET" \
		-timeout=10 -malloc_limit_mb=512 -rss_limit_mb=2048 \
		-print_final_stats=1 \
		-artifact_prefix="$WORK_DIR/artifacts/$target/" \
		"$WORK_DIR/corpus/$target" "$SOURCE_DIR/tests/fuzz/$target" \
		> "$WORK_DIR/$target.log" 2>&1 || true
	echo "$target: $(grep -m1 '^stat::number_of_executed_units' "$WORK_DIR/$target.log" || echo 'no stats')"
}
export -f run_target
export FUZZ_BIN_DIR SECONDS_PER_TARGET WORK_DIR SOURCE_DIR

JOBS=${FUZZ_JOBS:-$(nproc)}
printf '%s\n' "${TARGETS[@]}" | xargs -P "$JOBS" -I{} bash -c 'run_target {}'

status=0
for target in "${TARGETS[@]}"; do
	findings=$(find "$WORK_DIR/artifacts/$target" -type f | sort)
	if [ -n "$findings" ]; then
		status=1
		echo
		echo "=== $target found a problem ==="
		echo "$findings"
		grep -m1 -A30 -E '^==[0-9]+==ERROR|^SUMMARY|runtime error|ERROR: libFuzzer' "$WORK_DIR/$target.log" || true
	fi
done

if [ $status -eq 0 ]; then
	echo "No findings."
fi
exit $status
