#!/usr/bin/env bash
# Execute real AVR ELF test images through simavr, with negative controls.
set -euo pipefail
export LC_ALL=C
if (( $# != 2 )); then echo "usage: $0 CONFIG NEW_OUTPUT_DIRECTORY" >&2; exit 2; fi
config=$1
crc=0; rtu=1; mbap=1
case "$config" in
    bit) ;;
    nibble) crc=1;;
    byte) crc=2;;
    rtu) mbap=0;;
    mbap) rtu=0;;
    *) exit 2;;
esac
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -- "$2"
out=$(cd "$2" && pwd)
exec > >(tee "$out/campaign.log") 2>&1
cd "$root"
avr-gcc --version
dpkg-query -W libsimavr-dev avr-libc
git rev-parse HEAD
gcc -std=c11 -O2 -Wall -Wextra -Werror -isystem /usr/include/simavr \
    tests/avr/simavr_runner.c -lsimavr -lelf -o "$out/supervisor"
strict=(-mmcu=atmega2560 -std=c11 -Os -Wall -Wextra -Wpedantic -Wshadow
    -Wformat=2 -Wcast-align -Wconversion -Wsign-conversion -Werror)
defs=(-DEMBMODBUS_CFG_CRC_MODE="$crc" -DEMBMODBUS_CFG_ENABLE_RTU="$rtu"
    -DEMBMODBUS_CFG_ENABLE_MBAP="$mbap" -DEMBMODBUS_CFG_ENABLE_TCP=0)
incs=(-Iinclude -Isrc -Iports/rtu)
avr-gcc "${strict[@]}" -c tests/avr/avr_test_entry.c -o "$out/entry.o"
run_image() {
    local elf=$1 budget=$2 symbol addr
    symbol=$(avr-nm -S --defined-only "$elf" | awk '$4=="embmodbus_test_result" && $2=="00000001" {print $1}')
    [[ $symbol =~ ^0080[0-9a-fA-F]{4}$ ]] || { echo "Invalid mailbox symbol: $symbol"; return 2; }
    addr=$((16#$symbol - 0x800000))
    timeout 300 "$out/supervisor" "$elf" "$addr" "$budget"
}
link_image() {
    local elf=$1
    shift
    avr-gcc -mmcu=atmega2560 -Wl,--wrap=abort,--wrap=exit \
        -Wl,-Map,"$elf.map" "$out/entry.o" "$@" -o "$elf"
    avr-size "$elf"
    avr-readelf -h "$elf" | grep -F 'Atmel AVR'
}
for control in 0 1 2 3 4 5; do
    avr-gcc "${strict[@]}" -DCONTROL="$control" -c tests/avr/avr_supervisor_control.c -o "$out/control.o"
    elf="$out/control-$control.elf"
    link_image "$elf" "$out/control.o"
    actual=0
    run_image "$elf" 1000000 || actual=$?
    case "$control" in 0) expected=0;; 4) expected=4;; *) expected=3;; esac
    [[ $actual == "$expected" ]] || { echo "Control $control failed: $actual != $expected"; exit 1; }
    echo "AVR_CONTROL_PASS control=$control exit=$actual"
done
objects=()
for source in src/embmodbus_crc.c src/embmodbus_pdu.c src/embmodbus_rtu.c \
    src/embmodbus_mbap.c src/embmodbus_server.c ports/rtu/embmodbus_rtu_port.c; do
    obj="$out/$(basename "$source" .c).o"
    avr-gcc "${strict[@]}" "${defs[@]}" "${incs[@]}" -ffreestanding -c "$source" -o "$obj"
    objects+=("$obj")
done
avr-ar rcs "$out/libembmodbus.a" "${objects[@]}"
tests=(test_protocol)
if (( rtu )); then tests+=(test_rtu test_rtu_port); fi
if (( mbap )); then tests+=(test_mbap test_usb_binding); fi
for test in "${tests[@]}"; do
    avr-gcc "${strict[@]}" "${defs[@]}" "${incs[@]}" -Dmain=embmodbus_test_main \
        -c "tests/$test.c" -o "$out/$test.o"
    elf="$out/$test.elf"
    link_image "$elf" "$out/$test.o" "$out/libembmodbus.a"
    run_image "$elf" 4000000000
    echo "AVR_RUNTIME_PASS config=$config test=$test"
done
echo "AVR_CONFIG_PASS config=$config tests=${#tests[@]}"
