#!/usr/bin/env bash
# Run an isolated MBAP fuzz campaign and retain logs, corpus and failure artifacts.
set -euo pipefail
if (( $# < 2 || $# > 3 )); then
    echo "usage: $0 CONFIG NEW_OUTPUT_DIRECTORY [RUNS]" >&2
    exit 2
fi
case "$1" in
    dual) rtu=ON; tcp=ON; diag=ON;;
    mbap) rtu=OFF; tcp=ON; diag=ON;;
    stream-only) rtu=OFF; tcp=OFF; diag=OFF;;
    *) exit 2;;
esac
config=$1
runs=${3:-100000}
if [[ ! $runs =~ ^[1-9][0-9]{0,8}$ ]]; then
    echo "RUNS must be a positive decimal integer (at most nine digits)" >&2
    exit 2
fi
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -- "$2"
out=$(cd "$2" && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
mkdir "$out/artifacts" "$out/corpus"
exec > >(tee "$out/campaign.log") 2>&1
export ASAN_OPTIONS=halt_on_error=1:abort_on_error=1:detect_leaks=1
export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
clang --version
cmake --version
python3 --version
git -C "$root" rev-parse HEAD || true
python3 "$root/tests/fuzz/seed_mbap.py" "$out/seeds"
cp "$out"/seeds/* "$out/corpus/"
cmake -S "$root" -B "$build" -DCMAKE_C_COMPILER=clang \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DBUILD_TESTING=OFF -DEMBMODBUS_BUILD_FUZZERS=ON \
    -DEMBMODBUS_SANITIZE=OFF -DEMBMODBUS_ENABLE_RTU="$rtu" \
    -DEMBMODBUS_ENABLE_MBAP=ON -DEMBMODBUS_ENABLE_TCP="$tcp" \
    -DEMBMODBUS_ENABLE_DIAGNOSTICS="$diag" -DEMBMODBUS_ENABLE_FC06=ON
cmake --build "$build" --target fuzz_mbap --parallel 2
cp "$build/compile_commands.json" "$out/"
binary="$build/fuzz_mbap"
# Replay the immutable initial seeds without mutation before the campaign.
"$binary" -timeout=5 -artifact_prefix="$out/artifacts/" "$out"/seeds/*
"$binary" "$out/corpus" -seed=12345 -runs="$runs" -max_len=1024 \
    -timeout=5 -rss_limit_mb=1024 -print_final_stats=1 \
    -artifact_prefix="$out/artifacts/"
# Any retained failure artifact is an explicit failure, even if a tool exits zero.
if [[ -n $(find "$out/artifacts" -type f -print -quit) ]]; then
    echo "Unexpected fuzz artifact" >&2
    exit 1
fi
echo "FUZZ_MBAP_PASS config=$config requested_runs=$runs"
