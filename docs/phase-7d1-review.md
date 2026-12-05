# Phase 7D.1 — Cross-architecture build and ABI verification

Baseline: b962ecfb7e902df64ed33301f05bb6bea8ad02ff
Tested candidate: 086c4a950a0aa5b4ea46279688c44a2712964dea

## Scope and implementation

The cross workflow uses Ubuntu 24.04 and seven GCC target toolchains.
For each target it builds the five portable core translation units and
optional RTU reference adapter using strict C11, -Os, -ffreestanding,
and the existing warning set with -Werror. Five configurations cover
all CRC backends and RTU-only/MBAP-only. TCP is disabled in this
matrix; Linux socket adapter verification remains in host CI.
Compile-time ABI assertions verify int, size_t, data pointer width and
compiler byte order; ELF headers independently verify machine and byte
order. Archives and relocatable links are generated, with external
allocation symbol checks and retained defined/undefined symbol lists.
This is not a final firmware link or exhaustive dependency audit.

Linux cross targets additionally statically link and execute the
existing protocol, RTU, RTU adapter, MBAP and USB binding model tests
as applicable under QEMU user mode. Each target has 21 functional
executions (5+5+5+3+3); no disabled test stubs count as successes.

## Failed attempts and remediation

Run 1 (47483685168): AVR passed all five builds; six other targets
failed with GCC 13 -Werror=maybe-uninitialized on the RTU adapter
local token. pop() writes the token whenever it returns true and
the owner branches away on false. Under the existing serialized
queue contract this is consistent with a compiler data-flow false
positive, not a demonstrated runtime use of an indeterminate value.
The sole production change initializes token to EMBMODBUS_PORT_RX_FAULT
in embmodbus_port_service, retaining the control flow and all warnings.
Candidate abfa533bae4ad2a41808a9d4fcc3c1a0f53e9294 passed six targets
and 63 emulated tests; RV32 failed in partial linking with Picolibc's
final-image script referencing __tdata_source_end (Run 2, 47485017144).
The RV32 compile flags remain unchanged. The partial link now invokes
riscv64-unknown-elf-ld -m elf32lriscv -r directly, avoiding final-image
specs. No runtime library or firmware link success is inferred.

## Verified results — 2026-12-05

[Cross Architecture Run 3](https://github.com/sajjadiam/embmodbus/actions/runs/47486082666)
passed all seven jobs on the tested candidate. Every cross job log
was inspected for five build completion markers, target completion,
and the applicable runtime completion count.

| Target | GCC | int / pointer bits | Endian | Builds | Runtime | Job ID | Artifact ID |
| --- | --- | --- | --- | ---: | ---: | ---: | ---: |
| AVR ATmega2560 | 7.3.0 | 16 / 16 | LE | 5 | not run | 145567929643 | 15918516684 |
| Cortex-M0+ | 13.2.1 | 32 / 32 | LE | 5 | not run | 145567929486 | 15918671677 |
| Cortex-M4 | 13.2.1 | 32 / 32 | LE | 5 | not run | 145567929463 | 15918527619 |
| RV32IMAC | 13.2.0 | 32 / 32 | LE | 5 | not run | 145567929507 | 15917983082 |
| ARM Linux | 13.3.0 | 32 / 32 | LE | 5 | 21 | 145567929577 | 15918557475 |
| RV64 Linux | 13.3.0 | 32 / 64 | LE | 5 | 21 | 145567929313 | 15918462647 |
| s390x Linux | 13.3.0 | 32 / 64 | BE | 5 | 21 | 145567929545 | 15917999653 |

All 35 configurations and 63 foreign-architecture executions passed.
QEMU version 8.2.2. No allocation imports detected by the configured
symbol gate. Artifact upload confirmed; contents not independently
downloaded. Retention 14 days.

Regression job conclusions on the same candidate:
- [Host verification Run 22](https://github.com/sajjadiam/embmodbus/actions/runs/47486082634): 21/21.
- [Production analysis Run 20](https://github.com/sajjadiam/embmodbus/actions/runs/47486082643): 6/6.
- [Fuzzing Run 13](https://github.com/sajjadiam/embmodbus/actions/runs/47486082679): 16/16.

Total 50/50 CI jobs. Individual regression logs were not re-read.
Of 14 baseline production C/header blobs, 13 remain identical;
only the one-line RTU adapter change differs. Public headers and
core implementation are unchanged.

## Reproduce

    bash tests/run_cross.sh avr /tmp/cross-avr
    bash tests/run_cross.sh rv32 /tmp/cross-rv32
    bash tests/run_cross.sh s390x-linux /tmp/cross-s390x

Use new output directories and install the matching packages listed
in .github/workflows/cross.yml. Other targets: m0plus, m4, arm-linux,
rv64-linux. Runner and apt package revisions are not fully pinned.

References:
- https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html
- https://gcc.gnu.org/onlinedocs/gcc/AVR-Options.html
- https://sourceware.org/binutils/docs/ld/Options.html
- https://www.qemu.org/docs/master/user/main.html
- https://github.com/picolibc/picolibc

## Acceptance and residual gates

Phase 7D.1 is accepted within the scoped build/ABI and Linux
user-mode execution matrix. AVR compilation establishes a 16-bit int
ABI build, not runtime integer-promotion correctness. QEMU user mode
does not emulate physical UART, interrupts, DMA, or MCU timing.
No MSP430, PIC or Xtensa verification, full firmware links, stack/flash
measurements, WCET or physical hardware validation is claimed.
Next: Phase 7D.2 runtime tests on a 16-bit-int architecture. Evolved
fuzz corpus replay, independent interoperability, hardware and release
gates remain open.
