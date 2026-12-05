#!/usr/bin/env bash
# Strict cross-build of the complete portable core and optional RTU adapter.
# Linux targets additionally run existing tests as foreign ELF processes.
set -euo pipefail
export LC_ALL=C
if (( $# != 2 )); then
    echo "usage: $0 TARGET NEW_OUTPUT_DIRECTORY" >&2
    exit 2
fi
target=$1
cpu=()
emulator=
case "$target" in
    avr) prefix=avr; cpu=(-mmcu=atmega2560); bits=16; ptr=16; endian=little; machine='Atmel AVR';;
    m0plus) prefix=arm-none-eabi; cpu=(-mcpu=cortex-m0plus -mthumb); bits=32; ptr=32; endian=little; machine=ARM;;
    m4) prefix=arm-none-eabi; cpu=(-mcpu=cortex-m4 -mthumb -mfloat-abi=soft); bits=32; ptr=32; endian=little; machine=ARM;;
    rv32) prefix=riscv64-unknown-elf; cpu=(-march=rv32imac -mabi=ilp32 --specs=picolibc.specs); bits=32; ptr=32; endian=little; machine='RISC-V';;
    arm-linux) prefix=arm-linux-gnueabihf; bits=32; ptr=32; endian=little; machine=ARM; emulator=qemu-arm;;
    rv64-linux) prefix=riscv64-linux-gnu; bits=32; ptr=64; endian=little; machine='RISC-V'; emulator=qemu-riscv64;;
    s390x-linux) prefix=s390x-linux-gnu; bits=32; ptr=64; endian=big; machine='IBM S/390'; emulator=qemu-s390x;;
    *) echo "unknown target: $target" >&2; exit 2;;
esac
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -- "$2"
out=$(cd "$2" && pwd)
exec > >(tee "$out/campaign.log") 2>&1
cd "$root"
cc=$prefix-gcc
ar=$prefix-ar
nm=$prefix-nm
"$cc" --version
"$cc" "${cpu[@]}" -dumpmachine
"$ar" --version
if [[ -n $emulator ]]; then "$emulator" --version; fi
git rev-parse HEAD || true
strict=(-std=c11 -Os -Wall -Wextra -Wpedantic -Wshadow -Wformat=2
    -Wcast-align -Wconversion -Wsign-conversion -Werror)
incs=(-Iinclude -Isrc -Iports/rtu)
if [[ $endian == big ]]; then order=__ORDER_BIG_ENDIAN__; else order=__ORDER_LITTLE_ENDIAN__; fi
cat > "$out/abi.c" <<EOF
#include "embmodbus.h"
#include "embmodbus_rtu_port.h"
_Static_assert(sizeof(int) * CHAR_BIT == $bits, "unexpected int width");
_Static_assert(sizeof(void *) * CHAR_BIT == $ptr, "unexpected pointer width");
_Static_assert(sizeof(size_t) * CHAR_BIT == $ptr, "unexpected size_t width");
_Static_assert(__BYTE_ORDER__ == $order, "unexpected byte order");
int embmodbus_abi_probe(void) { return 0; }
EOF
sources=(src/embmodbus_crc.c src/embmodbus_pdu.c src/embmodbus_rtu.c
    src/embmodbus_mbap.c src/embmodbus_server.c ports/rtu/embmodbus_rtu_port.c)
for config in bit nibble byte rtu mbap; do
    dir="$out/$config"
    mkdir "$dir"
    crc=0; rtu=1; mbap=1
    case "$config" in
        nibble) crc=1;;
        byte) crc=2;;
        rtu) mbap=0;;
        mbap) rtu=0;;
    esac
    defs=(-DEMBMODBUS_CFG_CRC_MODE="$crc" -DEMBMODBUS_CFG_ENABLE_RTU="$rtu"
        -DEMBMODBUS_CFG_ENABLE_MBAP="$mbap" -DEMBMODBUS_CFG_ENABLE_TCP=0)
    objects=()
    for source in "${sources[@]}"; do
        obj="$dir/$(basename "$source" .c).o"
        "$cc" "${cpu[@]}" "${strict[@]}" "${incs[@]}" "${defs[@]}" \
            -ffreestanding -c "$source" -o "$obj"
        objects+=("$obj")
    done
    "$cc" "${cpu[@]}" "${strict[@]}" "${incs[@]}" "${defs[@]}" \
        -ffreestanding -c "$out/abi.c" -o "$dir/abi.o"
    "$ar" rcs "$dir/libembmodbus-portable.a" "${objects[@]}"
    # A relocatable link resolves all inter-TU references without board startup.
    if [[ $target == rv32 ]]; then
        # Picolibc specs inject a final-image linker script; do not use it
        # for a partial link. Explicitly select the ELF32 RISC-V emulation.
        "$prefix-ld" -m elf32lriscv -r "${objects[@]}" -o "$dir/combined.o"
    else
        "$cc" "${cpu[@]}" -nostdlib -r "${objects[@]}" -o "$dir/combined.o"
    fi
    readelf -h "$dir/combined.o" > "$dir/elf-header.txt"
    grep -F "$machine" "$dir/elf-header.txt"
    grep -F "$endian endian" "$dir/elf-header.txt"
    "$nm" -u "$dir/combined.o" | tee "$dir/undefined.txt"
    "$nm" --defined-only "$dir/combined.o" > "$dir/defined.txt"
    if grep -Eq '[[:space:]](malloc|calloc|realloc|free|aligned_alloc)$' "$dir/undefined.txt"; then
        echo "Unexpected allocation dependency" >&2
        exit 1
    fi
    echo "CROSS_BUILD_PASS target=$target config=$config int=$bits pointer=$ptr endian=$endian"
    if [[ -n $emulator ]]; then
        tests=(test_protocol)
        if (( rtu )); then tests+=(test_rtu test_rtu_port); fi
        if (( mbap )); then tests+=(test_mbap test_usb_binding); fi
        for test in "${tests[@]}"; do
            exe="$dir/$test"
            "$cc" "${cpu[@]}" "${strict[@]}" "${incs[@]}" "${defs[@]}" \
                -static "tests/$test.c" "$dir/libembmodbus-portable.a" -o "$exe"
            readelf -h "$exe" | grep -F "$machine"
            timeout 60 "$emulator" "$exe"
            echo "CROSS_RUNTIME_PASS target=$target config=$config test=$test"
        done
    fi
done
echo "CROSS_TARGET_PASS target=$target"
