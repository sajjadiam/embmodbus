# Phase 4A — Portable RTU port reference implementation (approved)

Baseline main: 65955e9874364ff47e42372565b75f638cb6a0b5. All original core source and public header Git blob hashes match the committed Phase 3 baseline. No core source or public header was changed. The optional port API and memory/ownership design are approved by the project owner. This is not a completed STM32G0 hardware port.

## Design decisions

- `ports/rtu/embmodbus_rtu_port.h/.c` implements an optional single-owner adapter between already ordered wire events and the RTU Server API. Board code supplies bounded critical-section and TX ownership callbacks. ISR never invokes the core or the application model. RX and timer publishers are serialized by the critical section; this is not a lock-free SPSC implementation. Critical sections must supply compiler/memory ordering and cover all publishers. `uintptr_t` is required by this optional adapter only.
- Caller supplies event ring, RTU ADU RX buffer, and one TX slot. One 16-bit token per byte or gap/fault event preserves ordering without independent byte/event queues. For example, 512 tokens use 1024 bytes, not a 512-byte RX ring; 256-byte RX ADU + 256-byte TX slot gives 1536 bytes storage excluding context. Queue capacity and owner budget are caller choices. This implementation deliberately does not replace the target motor project's existing 512-byte SPSC and three-slot pool. The core supports direct integration of that pool. Single-slot reference transport chosen for RTU (one outstanding request per bus; no stale response FIFO). A packed event representation is not required now.
- Overflow latches; no overwrite. Owner flushes the damaged epoch and delivers RX_FAULT. The board must subsequently publish a fresh valid GAP35. No truncated suffix is executed. Owner drains up to caller budget tokens and processes at most one frame boundary/request per call. While board owns TX, service polls exactly once, then returns WAIT (RX publishers may continue to queue). No wait loop.
- TX reserve precedes model; publish consumes reservation once and claims the response window under a short critical section. New queued RX activity before reserve fails closed without write, and new activity before publish fails closed without response replay; a write already committed cannot be undone. Board must independently reject stale/unsafe starts including start bits not yet represented by RX tokens. No guarantee against a peer collision or an ambiguous write after transport failure. Async TX completion is physical TC + turnaround and memory release, not DMA complete alone. Unrecognized completion status retains storage and latches fault. Reset requires producer fencing and physical quiescence. Core reset cannot free in-flight board storage.
- Adapter is optional, `EMBMODBUS_BUILD_RTU_PORT=ON`; default OFF. No new dependency on STM32/HAL in core. Hardware binding plan, ST evidence and board blockers in `ports/stm32g0/README.md`.

## Executed validation

GCC 14.2.0 and Clang 17.0.0, strict warnings with -Werror, C11, ASan/UBSan. `bash tests/run_matrix.sh`: 16/16 compiler/configuration runs passed, 16 protocol test executions, 14 actual RTU lifecycle and 14 actual reference-port test executions; two MBAP-only builds do not enable RTU. No sanitizer errors reported. Port tests use a single-thread fake board (not an IRQ concurrency proof): bounded consumption, queue wrap and overflow, recovery, TX buffer immutability, DMA-only WAIT, reset refusal while owned, physical completion, async fault, invalid completion, rejection of stale queued activity, publication refusal after commit, broadcast with later queued bytes, and receive injection during a model callback. All are deterministic; no physical wire or real DMA tested.

Clang 17 freestanding compile of adapter source to relocatable ELF objects for Cortex-M0+ (ARM EABI5) and RV32IMAC/ILP32 (RISC-V), strict C11 and -Os; both successful. `size` text/data/bss: ARM 1364/0/0, RISC-V 1528/0/0 bytes. This is object-only, not complete core cross-build, link, firmware, or target execution. Toolchain arm-none-eabi-gcc and ST SDK were not available in the local environment. These are size-tool aggregates, not final flash/RAM usage.

Reproduce host matrix:

```sh
bash tests/run_matrix.sh
```

Reproduce adapter-only cross-compile from root (repeat with `--target=riscv32-none-elf -march=rv32imac -mabi=ilp32`):

```sh
clang --target=arm-none-eabi -mcpu=cortex-m0plus -mthumb -ffreestanding \
  -std=c11 -Os -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 \
  -Wcast-align -Wconversion -Wsign-conversion -Werror \
  -Iinclude -Iports/rtu -c ports/rtu/embmodbus_rtu_port.c -o port-arm.o
```

## Approval and open hardware gate

Phase 4A reference port and its API approved by the project owner on 2026-12-03. Source and tests are unchanged from the reviewed snapshot. No production timing, STM32 register driver, actual board pinout, actual transceiver, full current silicon errata review, WCET, physical interoperability or MCU application link claimed. Hardware step is incomplete. No core API changes or MBAP/Client changes. The fake board proves only its own modeled ownership behavior, not physical collision detection, interrupt races or legal gap discrimination.
