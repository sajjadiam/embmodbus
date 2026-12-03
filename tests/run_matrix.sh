#!/usr/bin/env bash
# Phase 5 host compiler/configuration matrix. No build artifacts in the source tree.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
base=$(mktemp -d)
trap 'rm -rf "$base"' EXIT
for cc in gcc clang; do
    for cfg in bit nibble byte rtu mbap readonly writeonly nofc; do
        flags=()
        case "$cfg" in
            nibble) flags=(-DEMBMODBUS_CRC_MODE=1);;
            byte) flags=(-DEMBMODBUS_CRC_MODE=2);;
            rtu) flags=(-DEMBMODBUS_ENABLE_MBAP=OFF -DEMBMODBUS_ENABLE_TCP=OFF);;
            mbap) flags=(-DEMBMODBUS_ENABLE_RTU=OFF);;
            readonly) flags=(-DEMBMODBUS_ENABLE_FC06=OFF -DEMBMODBUS_ENABLE_FC16=OFF -DEMBMODBUS_ENABLE_DIAGNOSTICS=OFF);;
            writeonly) flags=(-DEMBMODBUS_ENABLE_FC03=OFF -DEMBMODBUS_ENABLE_FC04=OFF);;
            nofc) flags=(-DEMBMODBUS_ENABLE_FC03=OFF -DEMBMODBUS_ENABLE_FC04=OFF -DEMBMODBUS_ENABLE_FC06=OFF -DEMBMODBUS_ENABLE_FC16=OFF);;
        esac
        b="$base/$cc-$cfg"
        cmake -S "$root" -B "$b" -DCMAKE_C_COMPILER="$cc" -DEMBMODBUS_SANITIZE=ON -DEMBMODBUS_BUILD_RTU_PORT=ON -DEMBMODBUS_BUILD_TCP_PORT=ON "${flags[@]}" >/dev/null
        cmake --build "$b" >/dev/null
        ctest --test-dir "$b" --output-on-failure
        echo "$cc $cfg PASS"
    done
done
