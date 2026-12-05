#!/usr/bin/env bash
# Isolated CRC-call interval, simulated AVR cycles; not hardware WCET.
set -euo pipefail
export LC_ALL=C
if (( $# != 1 )); then exit 2; fi
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -- "$1"
out=$(cd "$1" && pwd)
cd "$root"
exec > >(tee "$out/campaign.log") 2>&1
avr-gcc --version
dpkg-query -W libsimavr-dev avr-libc
git rev-parse HEAD
gcc -std=c11 -O2 -Wall -Wextra -Werror -isystem /usr/include/simavr \
    tests/avr/simavr_runner.c -lsimavr -lelf -o "$out/supervisor"
strict=(-mmcu=atmega2560 -std=c11 -Os -Wall -Wextra -Wpedantic
    -Wshadow -Wformat=2 -Wcast-align -Wconversion -Wsign-conversion -Werror)
for crc in 0 1 2; do
    avr-gcc "${strict[@]}" -ffreestanding -Iinclude -Isrc \
        -DEMBMODBUS_CFG_CRC_MODE="$crc" -c src/embmodbus_crc.c -o "$out/crc-$crc.o"
    for length in 0 8 64 256; do
        elf="$out/crc-$crc-$length.elf"
        avr-gcc "${strict[@]}" -Iinclude -Isrc -DBENCH_LENGTH="$length" \
            -DEMBMODBUS_CFG_CRC_MODE="$crc" tests/avr/crc_bench.c \
            "$out/crc-$crc.o" -Wl,-Map,"$elf.map" -o "$elf"
        symbol=$(avr-nm -S --defined-only "$elf" | awk '$4=="embmodbus_test_result" && $2=="00000001" {print $1}')
        [[ $symbol =~ ^0080[0-9a-fA-F]{4}$ ]]
        addr=$((16#$symbol - 0x800000))
        log="$elf.log"
        timeout 60 "$out/supervisor" "$elf" "$addr" 100000000 | tee "$log"
        cycles=$(sed -n 's/^AVR_INTERVAL cycles=//p' "$log")
        [[ $cycles =~ ^[1-9][0-9]*$ ]]
        echo "CRC_BENCH mode=$crc length=$length repeats=256 cycles=$cycles"
    done
done
echo CRC_BENCH_PASS
