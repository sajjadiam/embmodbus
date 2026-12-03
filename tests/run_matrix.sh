#!/usr/bin/env bash
# Host matrix. Optional compiler/configuration arguments select one CI cell.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
compilers=(gcc clang)
configs=(bit nibble byte rtu mbap readonly writeonly nofc release usb-only)
if (( $# != 0 && $# != 2 )); then
    echo "usage: $0 [gcc|clang configuration]" >&2
    exit 2
fi
if (( $# == 2 )); then
    case "$1" in gcc|clang) compilers=("$1");; *) exit 2;; esac
    case "$2" in bit|nibble|byte|rtu|mbap|readonly|writeonly|nofc|release|usb-only) configs=("$2");; *) exit 2;; esac
fi
base=$(mktemp -d)
trap 'rm -rf "$base"' EXIT
export ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}halt_on_error=1:abort_on_error=1"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:+$UBSAN_OPTIONS:}halt_on_error=1:print_stacktrace=1"
for cc in "${compilers[@]}"; do
    for cfg in "${configs[@]}"; do
        flags=()
        case "$cfg" in
            nibble) flags=(-DEMBMODBUS_CRC_MODE=1);;
            byte) flags=(-DEMBMODBUS_CRC_MODE=2);;
            rtu) flags=(-DEMBMODBUS_ENABLE_MBAP=OFF -DEMBMODBUS_ENABLE_TCP=OFF);;
            mbap) flags=(-DEMBMODBUS_ENABLE_RTU=OFF);;
            readonly) flags=(-DEMBMODBUS_ENABLE_FC06=OFF -DEMBMODBUS_ENABLE_FC16=OFF -DEMBMODBUS_ENABLE_DIAGNOSTICS=OFF);;
            writeonly) flags=(-DEMBMODBUS_ENABLE_FC03=OFF -DEMBMODBUS_ENABLE_FC04=OFF);;
            nofc) flags=(-DEMBMODBUS_ENABLE_FC03=OFF -DEMBMODBUS_ENABLE_FC04=OFF -DEMBMODBUS_ENABLE_FC06=OFF -DEMBMODBUS_ENABLE_FC16=OFF);;
            release) flags=(-DCMAKE_BUILD_TYPE=Release -DEMBMODBUS_SANITIZE=OFF);;
            usb-only) flags=(-DEMBMODBUS_ENABLE_RTU=OFF -DEMBMODBUS_ENABLE_TCP=OFF);;
        esac
        b="$base/$cc-$cfg"
        cmake -S "$root" -B "$b" -DCMAKE_C_COMPILER="$cc" -DCMAKE_BUILD_TYPE=Debug \
            -DBUILD_TESTING=ON -DEMBMODBUS_SANITIZE=ON -DEMBMODBUS_BUILD_RTU_PORT=ON \
            -DEMBMODBUS_BUILD_TCP_PORT=ON -DEMBMODBUS_REQUIRE_TCP_FAULT_TEST=ON "${flags[@]}"
        cmake --build "$b" --parallel "${EMBMODBUS_BUILD_JOBS:-2}"
        ctest --test-dir "$b" --output-on-failure --timeout 30 --no-tests=error
        echo "$cc $cfg PASS"
    done
done
