#!/usr/bin/env bash
# Linked section accounting, not a runnable firmware or stack benchmark.
set -euo pipefail
export LC_ALL=C
if (( $# != 2 )); then echo "usage: $0 TARGET NEW_OUTPUT_DIRECTORY" >&2; exit 2; fi
target=$1
case "$target" in
    avr) prefix=avr; cpu=(-mmcu=atmega2560); link=();;
    m0plus) prefix=arm-none-eabi; cpu=(-mcpu=cortex-m0plus -mthumb); link=(-nostartfiles -Wl,-T,tests/footprint/cortexm.ld);;
    m4) prefix=arm-none-eabi; cpu=(-mcpu=cortex-m4 -mthumb -mfloat-abi=soft); link=(-nostartfiles -Wl,-T,tests/footprint/cortexm.ld);;
    *) exit 2;;
esac
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -- "$2"
out=$(cd "$2" && pwd)
exec > >(tee "$out/campaign.log") 2>&1
cd "$root"
cc=$prefix-gcc
"$cc" --version
"$prefix-ld" --version
git rev-parse HEAD
python3 tests/footprint/test_sections.py -v
python3 tests/footprint/test_gate.py -v
strict=(-std=c11 -Os -Wall -Wextra -Wpedantic -Wshadow -Wformat=2
    -Wcast-align -Wconversion -Wsign-conversion -Werror
    -ffreestanding -ffunction-sections -fdata-sections)
incs=(-Iinclude -Isrc -Iports/rtu)
"$cc" "${cpu[@]}" "${strict[@]}" -c tests/footprint/footprint_entry.c -o "$out/entry.o"
for config in baseline bit nibble byte rtu mbap bit-port diag-off read-only write-only nofc; do
    dir="$out/$config"
    mkdir "$dir"
    crc=0; rtu=1; mbap=1; port=0; table=0; diag=1; read_fc=1; write_fc=1
    case "$config" in
        nibble) crc=1; table=32;;
        byte) crc=2; table=512;;
        rtu) mbap=0;;
        mbap) rtu=0;;
        bit-port) port=1;;
        diag-off) diag=0;;
        read-only) write_fc=0;;
        write-only) read_fc=0;;
        nofc) read_fc=0; write_fc=0;;
    esac
    defs=(-DEMBMODBUS_CFG_CRC_MODE="$crc" -DEMBMODBUS_CFG_ENABLE_RTU="$rtu"
        -DEMBMODBUS_CFG_ENABLE_MBAP="$mbap" -DEMBMODBUS_CFG_ENABLE_TCP=0
        -DEMBMODBUS_CFG_ENABLE_DIAGNOSTICS="$diag"
        -DEMBMODBUS_CFG_ENABLE_FC03="$read_fc" -DEMBMODBUS_CFG_ENABLE_FC04="$read_fc"
        -DEMBMODBUS_CFG_ENABLE_FC06="$write_fc" -DEMBMODBUS_CFG_ENABLE_FC16="$write_fc")
    objects=()
    roots=()
    if [[ $config != baseline ]]; then
        sources=(src/embmodbus_crc.c src/embmodbus_pdu.c src/embmodbus_rtu.c
            src/embmodbus_mbap.c src/embmodbus_server.c)
        api=(embmodbus_init embmodbus_feed embmodbus_service embmodbus_reset
            embmodbus_regs_set embmodbus_regs_get)
        if (( diag )); then api+=(embmodbus_get_diag); fi
        if (( rtu )); then api+=(embmodbus_rtu_event embmodbus_rtu_timing); fi
        if (( port )); then
            sources+=(ports/rtu/embmodbus_rtu_port.c)
            api+=(embmodbus_port_init embmodbus_port_rx_event embmodbus_port_service embmodbus_port_reset)
        fi
        for symbol in "${api[@]}"; do roots+=("-Wl,-u,$symbol"); done
        for source in "${sources[@]}"; do
            obj="$dir/$(basename "$source" .c).o"
            "$cc" "${cpu[@]}" "${strict[@]}" "${incs[@]}" "${defs[@]}" -fstack-usage -c "$source" -o "$obj"
            objects+=("$obj")
        done
    fi
    if [[ $config != baseline ]]; then
        "$cc" "${cpu[@]}" "${strict[@]}" "${incs[@]}" "${defs[@]}" \
            -c tests/footprint/context_probe.c -o "$dir/context-probe.o"
        "$prefix-nm" -S --defined-only "$dir/context-probe.o" > "$dir/context-symbols.txt"
        python3 tests/footprint/report_resources.py "$target" "$config" "$dir"
    fi
    elf="$dir/image.elf"
    "$cc" "${cpu[@]}" "${link[@]}" -Wl,--gc-sections,-Map,"$dir/image.map" \
        "${roots[@]}" "$out/entry.o" "${objects[@]}" -o "$elf"
    "$prefix-objdump" -h "$elf" > "$dir/sections.txt"
    "$prefix-objdump" -t "$elf" > "$dir/symbols.txt"
    "$prefix-nm" -S --defined-only "$elf" > "$dir/nm.txt"
    "$prefix-size" -A "$elf" > "$dir/size.txt"
    if [[ $config != baseline ]]; then
        for symbol in "${api[@]}"; do
            grep -Eq "[[:space:]]$symbol$" "$dir/nm.txt"
        done
    fi
    if grep -Eq '[[:space:]](malloc|calloc|realloc|free|aligned_alloc)$' "$dir/nm.txt"; then
        echo "Unexpected allocation symbol" >&2; exit 1
    fi
    python3 tests/footprint/footprint_sections.py "$target" "$config" "$dir" "$table"
    python3 tests/footprint/footprint_gate.py "$target" "$config" "$dir/footprint.json"
done
echo "FOOTPRINT_TARGET_PASS target=$target"
