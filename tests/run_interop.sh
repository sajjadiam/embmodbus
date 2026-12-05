#!/usr/bin/env bash
# Independent libmodbus client against actual portable adapters.
set -euo pipefail
export LC_ALL=C
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
mkdir -- "$1"
out=$(cd "$1" && pwd)
cd "$root"
pkg-config --modversion libmodbus
gcc --version
git rev-parse HEAD
strict=(-std=c11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wformat=2
    -Wcast-align -Wconversion -Wsign-conversion -Werror)
gcc "${strict[@]}" -Iinclude -Isrc -Iports/rtu -Iports/posix \
    src/embmodbus_{crc,pdu,rtu,mbap,server}.c \
    ports/rtu/embmodbus_rtu_port.c ports/posix/embmodbus_tcp_port.c \
    tests/interop/interop_server.c -o "$out/server"
gcc "${strict[@]}" $(pkg-config --cflags libmodbus) \
    tests/interop/interop_client.c $(pkg-config --libs libmodbus) -o "$out/client"
python3 tests/interop/run.py "$out/server" "$out/client" | tee "$out/campaign.log"
