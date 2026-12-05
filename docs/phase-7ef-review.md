# Phase 7E–7F — Resource and independent interoperability review

Tested commit: b21252040f03f99b2e11231bcd6ff05b7d3acc26.
Date: 2026-12-05.
Scope: pre-hardware server verification, not a release qualification.

## Evidence

All 60 CI jobs on the tested commit passed:
- [Host verification](https://github.com/sajjadiam/embmodbus/actions/runs/47504505303): 21/21.
- [Production analysis](https://github.com/sajjadiam/embmodbus/actions/runs/47504505374): 6/6.
- [Fuzzing](https://github.com/sajjadiam/embmodbus/actions/runs/47504505321): 16/16.
- [Cross architecture](https://github.com/sajjadiam/embmodbus/actions/runs/47504505397): 7/7.
- [AVR runtime](https://github.com/sajjadiam/embmodbus/actions/runs/47504505364): 5/5.
- [Linked footprint](https://github.com/sajjadiam/embmodbus/actions/runs/47504505336): 3/3.
- [CRC benchmark](https://github.com/sajjadiam/embmodbus/actions/runs/47504505357): 1/1.
- [Independent interoperability](https://github.com/sajjadiam/embmodbus/actions/runs/47504505320): 1/1.

All five new measurement/interoperability job logs inspected.
Existing regression job conclusions checked; individual regression
logs not re-read. Artifact uploads confirmed, archives not downloaded.

## 7E.1/2/5 — Linked memory and ABI costs

See phase-7e1-review.md for initial baseline methodology.
All 33 linked measurements completed on AVR, Cortex-M0+ and M4.
Flash payload in bytes (includes each target's synthetic baseline):

| Configuration | AVR | M0+ | M4 |
| --- | ---: | ---: | ---: |
| baseline | 262 | 2 | 2 |
| bit | 5246 | 3204 | 2952 |
| nibble | 5314 | 3236 | 2992 |
| byte | 5750 | 3704 | 3460 |
| rtu | 3946 | 2580 | 2312 |
| mbap | 3486 | 2088 | 2160 |
| bit-port | 7546 | 4460 | 4140 |
| diag-off | 4560 | 2960 | 2728 |
| read-only | 5100 | 3036 | 2788 |
| write-only | 5094 | 3088 | 2844 |
| nofc | 4642 | 2852 | 2604 |

The original 21 values exactly match the earlier run. AVR initialized
RAM: 0 baseline, 40 nibble, 520 byte, 0 mbap, 8 all other configurations.
All ARM initialized RAM and all uninitialized RAM are zero.
The CRC nibble/byte tables occupy 32/512 bytes in AVR SRAM and ARM
flash. These are section payloads, not complete board firmware budgets.

ABI object sizes, bytes:

| Object | AVR | M0+ | M4 |
| --- | ---: | ---: | ---: |
| core dual | 83 | 108 | 108 |
| core RTU-only | 77 | 100 | 100 |
| core dual without diagnostics | 35 | 60 | 60 |
| config | 25 | 44 | 44 |
| PDU plan | 18 | 24 | 24 |
| diagnostics type | 48 | 48 | 48 |
| port dual | 125 | 188 | 188 |
| port RTU-only | 119 | 180 | 180 |
| port dual without diagnostics | 77 | 140 | 140 |

Port contains core; do not double count. Probes are not linked into
the measured images. Example Cortex-M RTU-only caller storage:
180 + 256 RX + 256 TX + 2*260 event entries = 1212 bytes.
Queue capacity is a design example, not a proved minimum. Excludes
application map, physical board state, DMA buffers, stack and alignment
between separately allocated objects.

Keep diagnostics enabled for initial hardware bring-up.
Feature selection is the existing optimization mechanism. No production
change proposed from these results. AVR program-space table placement
optimization deferred; not a blocker for STM32G0. ARM Nibble adds 32
bytes on M0+ over Bitwise in the dual-core image; its actual target
speed must be measured before selecting a permanent backend.

## 7E.3 — Compiler stack records

Maximum individual reported frame in bytes:

| Configuration | AVR | M0+ | M4 |
| --- | ---: | ---: | ---: |
| bit/nibble/byte | 60 | 96 | 80 |
| rtu | 58 | 104 | 96 |
| mbap | 74 | 120 | 112 |
| bit-port | 61 | 128 | 136 |
| diag-off | 58 | 96 | 80 |
| read-only/write-only/nofc | 60 | 96 | 80 |

30 non-baseline context/stack configurations inspected by the resource
script. Unbounded/unknown qualifiers rejected. Largest frame is
embmodbus_service except bit-port (embmodbus_port_init).
This is not transitive call-chain stack analysis; indirect callbacks,
library functions, ISR nesting and application stack remain to be
accounted for in the board firmware. No global maximum asserted.

## 7E.4 — Isolated CRC benchmark

AVR-GCC 7.3.0, ATmega2560 under simavr, 16 MHz nominal clock.
256 chained calls per image with identical deterministic input and
seed across backends. Independent CRC result computed outside the
timed interval. The interval includes loop, function-call and mailbox
completion overhead, not startup/reference computation.

| Length (bytes) | Bitwise cycles | Nibble cycles | Byte cycles |
| --- | ---: | ---: | ---: |
| 0 | 6156 | 6156 | 6156 |
| 8 | 264211 | 163852 | 53260 |
| 64 | 2070411 | 1267724 | 382988 |
| 256 | 8263246 | 5052428 | 1513484 |

12/12 images passed; 3072 timed CRC calls. For 256-byte workloads,
subtracting the matching zero-length interval and dividing by 65536
processed bytes gives approximately 126, 77, 23 cycles/byte. These
are empirical simulated incremental costs, not WCET or STM32 cycles.
No universal backend choice inferred. Physical benchmark deferred.

## 7E.6 — Regression gates

21/21 actual baseline-configuration gates passed. Flash limit:
previous linked payload + max(64, ceil(5% of previous payload)).
RAM cannot exceed prior initialized RAM and uninitialized RAM must
remain zero for these configurations. 27 accounting/gate unit-test
invocations (9 per target), including negative controls.
The four additional feature configurations per target are measured
but do not yet have dedicated thresholds. Stack and cycle thresholds
are not asserted before target measurement. Toolchain package
revisions are not fully pinned. Limits are provisional engineering
choices, not MCU capacity specifications.

## 7F — Independent interoperability

libmodbus 3.1.10 client, separate processes. No embmodbus encoder
or header in the client. Actual production TCP and RTU adapters.
Both TCP loopback and RTU PTY passed FC03, FC04, FC06, FC16,
maximum 125-register reads and 123-register writes, illegal address
exceptions and unchanged holding register after invalid write.
Each server reported exactly two successful writes. TCP also passed
reconnect and unit IDs 0/255 on the new session.
PTY uses 8N1 and synthesized ordered silence; no UART timing,
parity, DE/RE, RS485 electrical or broadcast interoperability
qualification is claimed. No physical serial link used.

## Reproduction and artifacts

    bash tests/run_footprint.sh m0plus /tmp/footprint-m0plus
    bash tests/run_crc_bench.sh /tmp/crc-bench
    bash tests/run_interop.sh /tmp/interop

Use fresh output directories and workflow-listed dependencies.
Other footprint targets: avr, m4.
Artifact IDs: AVR footprint 15926341262, M0+ 15926098261,
M4 15925834451, CRC 15926301450, interoperability 15926520058.
Retention 14 days.

References:
- https://gcc.gnu.org/onlinedocs/gcc/Developer-Options.html
- https://sourceware.org/binutils/docs/ld/Scripts.html
- https://avrdudes.github.io/avr-libc/
- https://libmodbus.org/reference/
- https://www.modbus.org/modbus-specifications

## Handoff

The scoped pre-hardware resource and independent interoperability
campaigns are accepted. Phase 7E/7F software evidence is sufficient
to begin the STM32G0 hardware driver, not to release the server.
Production optimization deferred unless real measurements justify it.
Physical stack/cycle measurements, board firmware, ordered RTU gap
generation, receive faults, TX admission, DMA memory ownership,
wire TC and DE/RE turnaround remain open. Independent evolved fuzz
corpus replay and release/license decisions also remain open.
Do not start driver implementation until the hardware integration
contract is reviewed with the maintainer.
