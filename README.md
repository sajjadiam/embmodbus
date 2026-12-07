# embmodbus

Portable, bounded, non-blocking Modbus library for embedded systems, written in C11. Server-first development; Client is planned, not implemented.

## Current status — 2026-12-07

**Portable Server software verified; isolated STM32G0 RS485 RTU and USB CDC MBAP HIL passed functional, endurance and selected recovery tests. Concurrent transports, exact RTU timing and production qualification remain open.**

The portable RTU/MBAP Server, optional RTU reference adapter and Linux TCP adapter have completed the scoped Phase 0–7F software verification. The **STM32G0 Transport Integration (Phase 4B hardware gate)** has physical evidence from the existing motor-controller TEST_RS485 and TEST_USB targets. See the [RS485 HIL report](docs/stm32g0-rs485-hil-2026-12-07.md) and [USB MBAP HIL report](docs/stm32g0-usb-mbap-hil-2026-12-07.md): 45,268 selected transactions across RTU and USB endurance/pipeline campaigns, zero unexpected host failures or automatic retries. Full hardware qualification remains open. Do not write another board driver merely to duplicate those ports. Keep this repository portable; implement board-specific integration in the consuming firmware repository.

| Component | State |
| --- | --- |
| RTU, MBAP Server; FC03, FC04, FC06, FC16 | Implemented and software-tested |
| Bitwise, nibble and byte CRC | Implemented and differential-tested |
| Portable RTU event/ownership adapter | Implemented and software-tested |
| Linux TCP adapter | Implemented and independent-client tested |
| USB CDC ACM MBAP | Isolated TEST_USB HIL PASS: functional, endurance, pipeline backpressure, selected fault recovery and interrupted TX ownership |
| STM32G0 RS485 Modbus binding | Isolated TEST_RS485 HIL PASS: 8E1 at five rates, 8N2 at 115200, selected fault recovery and exploratory gaps |
| Independent interoperability | libmodbus 3.1.10 TCP loopback and RTU PTY PASS |
| Physical Modbus traffic, simultaneous USB/RS485, board timing | Physical RTU and USB MBAP traffic PASS; simultaneous transports and exact timing gates OPEN |
| Client, server release, license | Open |

Verified software baseline: [b212520](https://github.com/sajjadiam/embmodbus/commit/b21252040f03f99b2e11231bcd6ff05b7d3acc26). Subsequent documentation-only commit [6bf43a8](https://github.com/sajjadiam/embmodbus/commit/6bf43a8c3c55545bca407a1006b9d1c894110235) also passed **60/60 CI jobs** across eight workflows. See [Actions](https://github.com/sajjadiam/embmodbus/actions) and [Phase 7E–7F measured results](docs/phase-7ef-review.md).

## Design and supported scope

- C11, 8-bit bytes, caller-owned buffers and contexts; no heap or mutable global state in the core.
- Bare-metal or RTOS; one serialized owner for each instance, no core/model calls in an ISR.
- Explicit non-blocking backpressure, buffer ownership and session reset. No busy waits.
- Hardware, application register map, authorization, safety and long-running operations belong outside the core.
- Multiple independent Server instances may share a coherent application data model under a serialized owner.

| Transport | Framing | Maximum ADU |
| --- | --- | ---: |
| RS485 half-duplex | Modbus RTU | 256 B |
| Ethernet/Wi-Fi | Modbus TCP (MBAP) | 260 B |
| USB CDC ACM | Project-specific MBAP byte stream, no TCP/IP | 260 B |

USB MBAP is not standardized Modbus TCP over a network, nor RTU-over-USB. The host needs a compatible byte-stream client. Maximum PDU is 253 B.

| Function | Operation | Supported limit |
| --- | --- | --- |
| FC03 (0x03) | Read Holding Registers | 125 registers |
| FC04 (0x04) | Read Input Registers | 125 registers |
| FC06 (0x06) | Write Single Register | 1 register |
| FC16 (0x10) | Write Multiple Registers | 123 registers |

No Client API, coils, discrete inputs or other function codes are claimed. Later API or architectural changes require review.

## Build and integrate

### Linux host verification

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DEMBMODBUS_BUILD_RTU_PORT=ON \
  -DEMBMODBUS_BUILD_TCP_PORT=ON \
  -DEMBMODBUS_SANITIZE=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
bash tests/run_matrix.sh
```

The optional Linux adapter requires Linux sockets. GCC/Clang sanitizer support is required for the above sanitizer configuration. See the CI workflows for exact dependencies.

### Embedded / Keil / non-CMake integration

Pin a verified commit; import both public headers from `include/` and compile these five production source files:

```text
src/embmodbus_crc.c
src/embmodbus_pdu.c
src/embmodbus_rtu.c
src/embmodbus_mbap.c
src/embmodbus_server.c
```

Include directories: `include/`, `src/`. Select C11 and the target's actual CPU/ABI. When using the optional portable RTU adapter also compile `ports/rtu/embmodbus_rtu_port.c` and add `ports/rtu/` to include paths. Do not compile tests or `ports/posix/` into the MCU firmware. Do not import an unverified board driver from this repository: none is delivered.

Recommended initial dual-transport bring-up definitions (same in every translation unit, including Application):

```text
EMBMODBUS_CFG_ENABLE_RTU=1
EMBMODBUS_CFG_ENABLE_MBAP=1
EMBMODBUS_CFG_ENABLE_TCP=0
EMBMODBUS_CFG_CRC_MODE=0
EMBMODBUS_CFG_ENABLE_FC03=1
EMBMODBUS_CFG_ENABLE_FC04=1
EMBMODBUS_CFG_ENABLE_FC06=1
EMBMODBUS_CFG_ENABLE_FC16=1
EMBMODBUS_CFG_ENABLE_DIAGNOSTICS=1
```

CRC 0 = bitwise, 1 = nibble, 2 = byte. Keep diagnostics enabled and use the default bitwise backend until measured target performance justifies a change. For separate USB/RTU-only builds disable the unused framer; at least one must remain enabled. TCP requires MBAP. Feature definitions may change context layout; rebuild all sources together. CMake equivalents omit the CFG infix, e.g. `EMBMODBUS_ENABLE_TCP=OFF` and `EMBMODBUS_CRC_MODE=0`. Use `BUILD_TESTING=OFF` for a library-only cross-build.

Allocate a separate RX assembly buffer and TX storage/transport for each instance. Initialize with `embmodbus_init()`, implement model read/write and transport reserve/publish/abort callbacks, and call `embmodbus_feed()` / `embmodbus_service()` from the owner. Retain every unconsumed input suffix using feed.consumed, including on OK/WAIT. For RTU also deliver ordered gap/fault events via `embmodbus_rtu_event()`, or use `embmodbus_port_init()`, `embmodbus_port_rx_event()`, `embmodbus_port_service()` and `embmodbus_port_reset()` with the reference adapter. Follow the Doxygen ownership and reset preconditions in [embmodbus.h](include/embmodbus.h) and [RTU port header](ports/rtu/embmodbus_rtu_port.h).

Reserve TX capacity before invoking a model write. Validate a full register range and permissions before any write side effects; commit the block atomically. No direct motor actuation, flash operation or unbounded callback in the protocol path. A lost response does not imply a failed write; do not automatically replay ambiguous commands.

## STM32G0 integration handoff

Reference consumer: [STM32G0B1 Motor Controller](https://github.com/sajjadiam/stm32g0b1-motor-controller), evidence snapshot [5564ff1](https://github.com/sajjadiam/stm32g0b1-motor-controller/commit/5564ff16b04f61af3fe88b4b6c543036ef0ed13e), [FW-10 communications evidence](https://github.com/sajjadiam/stm32g0b1-motor-controller/blob/5564ff16b04f61af3fe88b4b6c543036ef0ed13e/docs/firmware/stages/FW-10-communications.md).

The board uses STM32G0B1CBT6 and THVD1450 with USART5 PB3 TX AF3, PB4 RX AF3, PB5 DE AF8 active-high, tied DE/nRE. Existing RS485 backend is interrupt-driven (not DMA); the bench uses TIM2 at nominal 1 MHz and 64 MHz MCU/peripheral clock. TIM2 is reserved for the panel encoder in the production resource plan; reallocate timing resources explicitly. Inspect current schematic, clocks, silicon revision, ST errata and IRQ ownership before changing initialization. USB uses the existing ST CDC/HAL/PCD port and fixed storage.

### Historical transport evidence (separate from embmodbus RTU HIL)

Current physical Modbus evidence: [TEST_RS485 report](docs/stm32g0-rs485-hil-2026-12-07.md) and [TEST_USB report](docs/stm32g0-usb-mbap-hil-2026-12-07.md). Historical raw transport data below are not counted as Modbus transactions.

| Existing transport test | Recorded result and scope |
| --- | --- |
| RS485 advanced clean campaign | 11,066/11,066 at 115200 8N1; 1,896,944 total wire bytes; matching MCU byte/transaction counters and zero reported UART/ring/transport faults in the advanced campaign (later FW-10 evidence) |
| RS485 baud matrix | Host PASS at 9600, 19200, 38400, 57600, 115200; lower four MCU counter reports pending |
| RS485 fault recovery | Abort, timeout, recovery, overflow, overrun and UART break sequences at 115200; subsequent transactions passed |
| Hardware Auto DE | Owner-reported logical edges: DE-to-start 13.02 us, last stop start-to-DE-off 9.78 us; 256-byte DE pulse 22.2 ms at 115200 8N1 |
| USB RX | Owner-reported 32,768 B before and after five reconnects without MCU reset; zero mismatches/extra/faults |
| USB TX | Fixed-slot implementation and full-duplex bench harness present; physical TX/duplex acceptance report not found in reviewed snapshot |

These are separate transport tests. The RS485 measurements do not prove RTU frame gaps, glitch-free DE, worst-case latency, A/B high-Z or EMC. The historical standalone raw USB TX/duplex acceptance record is not established by that snapshot; subsequent physical MBAP TX evidence is documented separately in the TEST_USB report. Existing motor production runtime remains HOLD. Do not enable communications to actuate the motor based on these results.

### Bring-up sequence (proposed)

- [x] Import pinned embmodbus into the motor-controller firmware; isolated inert TEST_RS485 bench.
- [x] Reuse existing TEST_USB (no new target): MBAP-only Server, inert register map, functional/endurance/backpressure and selected lifecycle HIL PASS.
- [x] Reuse existing TEST_RS485 (no new target): THVD1450/USART5 RTU Server, inert register model; functional/endurance and selected recovery HIL PASS.
- [ ] Integrate both instances under one owner; independent transport state, shared test register map, bounded scheduling and no starvation.
- [ ] Measure linked resources, timing and fault recovery on the actual board; retain raw evidence and compare to the gates below.
- [ ] Only after review, integrate real authorization/safety and application data map. Do not enable motor runtime during communication-only bench tests.

Both isolated bindings use the existing TEST_USB and TEST_RS485 targets. No new standalone HAL driver or DMA migration is required unless measured latency/CPU load demands it. Reuse must satisfy the following contracts.

### RS485 binding: ordered events and physical TX ownership

The consumer implementation and measured evidence are linked in the [HIL report](docs/stm32g0-rs485-hil-2026-12-07.md). The following requirements remain acceptance criteria, not claims that all gates have passed.

Read the [STM32G0 binding plan](ports/stm32g0/README.md) and [Phase 4A contract](docs/phase-4-review.md). Existing motor [RS485 Port](https://github.com/sajjadiam/stm32g0b1-motor-controller/tree/5564ff16b04f61af3fe88b4b6c543036ef0ed13e/firmware/MotorDriver/App/Communications/RS485/Port) and THVD1450 transport are the starting point.

1. Select the Modbus serial profile (start with 19200 8E1 or 8N2); existing 8N1 bench success is not a Modbus serial-line qualification. Recalculate DEAT/DEDT for the selected clock/baud and transceiver requirements.
2. Generate ordered UART byte, GAP15, GAP35 and RX_FAULT tokens. USART5 lacks receiver timeout; do not use UART IDLE alone, an aggregate byte ring, or main-loop polling silence as proof of RTU framing. A start bit can precede a gap deadline while RXNE arrives afterward. Verify timer/capture or bounded timestamp method and account for clock, character duration and IRQ uncertainty. Use `embmodbus_rtu_timing()` for nominal thresholds; verify actual wire timing against the Serial Line Guide.
3. Before TX admission, verify no new physical receive/start activity since the associated frame end, not just queue-empty/TC/IDLE. Adapt the existing driver to accept ownership or refuse without waiting or retaining references. Preserve ordered error and overflow recovery; require fresh legal GAP35 after reset.
4. Keep response immutable until all feeder references are retired, actual last stop bit is transmitted (USART TC), DE/RE turnaround is complete and RX is recoverable. DMA complete alone is not wire complete. If cancelling, keep ownership until safe. Existing transport return codes must be mapped deliberately; do not cast between unrelated status enums.

### USB binding: stream and session ownership

Read the full [USB binding contract](ports/usb/README.md) and [physical TEST_USB HIL report](docs/stm32g0-usb-mbap-hil-2026-12-07.md). Existing [USB Port](https://github.com/sajjadiam/stm32g0b1-motor-controller/tree/5564ff16b04f61af3fe88b4b6c543036ef0ed13e/firmware/MotorDriver/App/Communications/USB_CDC/Port) has a 64-byte packet buffer, 512-byte RX ring and three 260-byte TX slots.

| Core contract | Existing port candidate |
| --- | --- |
| Ordered byte input | usb_port_read(), preserve unread staged suffix and generation |
| TX reserve | usb_port_tx_reserve(), WAIT is no reservation |
| TX publish | usb_port_tx_publish(), consume reservation on all core return paths |
| TX abort | usb_port_tx_cancel(), release unpublished reservation |
| Bounded transport progress | usb_port_service() in owner context, never while a write view is outstanding |
| Link loss/reset | Fence admission, retire old transfers/slots, drain old callbacks and establish host boundary before core reset |

Validate every status mapping, capacity and view lifetime. USB packets and ZLPs are not MBAP boundaries. Use a distinct 260-byte core RX buffer; borrow TX slot storage only under the port ownership contract. A generation counter alone cannot exclude stale host FIFO bytes or distinguish all delayed completions. Establish a verified host-side fresh-stream boundary in addition to local quiescence. DTR, reconnect, mount or elapsed silence alone is insufficient. Stay fenced if either boundary cannot be proved. No automatic replay of ambiguous writes.

## Hardware test and measurement checklist

Run tests initially with an inert register map, not motor commands. Use an independent RTU client (e.g. libmodbus), and a compatible MBAP serial host client for USB. Keep exact expected response bytes, callback/write counts and before/after model values.

| Test group | What to exercise / observe | Acceptance |
| --- | --- | --- |
| Protocol | FC03/04/06/16, address edges, 125/123-register limits, unknown FC, illegal address/value, malformed lengths | Exact response/exception, no invalid side effect, no stale bytes |
| RTU framing | Valid and bad CRC, wrong unit, broadcast write/no response, min/max ADU, t1.5/t3.5 just below/at/above thresholds, start-before-deadline/end-after, timer wrap | Correct ordered events; reject damaged/ambiguous frames; recover only at fresh valid boundary |
| RS485 TX timing | Logic analyzer/scope on TX/RX, DE, timer/IRQ marker; first start, last stop, TC, DE setup/hold, long frame, RX turnaround, early competing request | No premature TX, buffer reuse or extra response; DE continuity and timing with measured margins |
| RS485 electrical | A/B waveform, termination, bias, ground/common-mode, transceiver enable/disable, EMI under target load | Within board/transceiver specs; document conditions and uncertainty |
| Faults | Parity/framing/noise/overrun, queue overflow, abort, timeout, reset during TX, stale IRQ, optional DMA fault if used | No truncated request execution; no internal replay; safe quiescence and next legal request succeeds |
| USB framing | All split offsets, coalesced ADUs, 64-byte boundaries, short/ZLP, max ADU, MBAP protocol/length faults and partial assembly timeout | Exact stream reconstruction; fail closed on byte loss or invalid header |
| USB lifecycle | TX pool full, slow host, disconnect/reset/suspend/resume during partial RX/queued/in-flight TX, delayed ACK, host stale queues and repeated transaction IDs | No stale response or slot release; bounded backpressure; both fences before reset/reopen |
| Concurrent instances | USB and RTU traffic sharing map; stall/recover one while other is active; mixed reads/writes | Coherent model, isolated sessions, no starvation, no duplicate write |
| Endurance | Min/max/mixed frames, varied baud and request pacing, loaded owner/IRQ paths | Zero unexplained mismatch, drop, timeout, CRC/error/overflow or unexpected write in clean run; log induced errors separately |

Suggested starting endurance campaign: 10,000 mixed transactions per active transport, then simultaneous traffic. This is a proposed engineering test count, not a normative compliance threshold. Test fastest intended configuration and minimum legal serial gaps; a zero host-side sleep is not proof of a minimum wire gap.

Record the following actual board measurements:

| Metric | Measurement method / evidence |
| --- | --- |
| Flash | Keil clean rebuild, MAP/AXF: Code + RO + initialized RW image; compare same target/config with and without library |
| RAM | RW + ZI, actual context sizes, rings/slots, RX staging, alignment, register map, driver/stack reservations; no double counting |
| Stack | Compiler .su/MAP call chains plus stack watermark under nested IRQs and simultaneous traffic; report remaining margin |
| CRC | Same deterministic inputs (0/8/64/256 B), all three modes, actual target timer/GPIO timing; check reference CRC; record overhead and clock |
| ISR and critical sections | GPIO strobes or available timer capture; measure RX/TX/timer/USB IRQ duration, interrupt-mask duration and worst observed service delay |
| RTU thresholds and DE | Calibrated scope/logic analyzer, actual baud and clock, start/stop timestamps, TX admission, DEAT/DEDT, physical turnaround; report guard margins |
| Latency and throughput | Request end to response start/end, min/median/p95/p99/max, bytes/s and CPU load for isolated and simultaneous traffic |
| Queue/slot high-water | Peak RTU event depth, USB RX ring, pending staged bytes, TX slots, WAIT counts and fault counters |
| Recovery | Time to quiescence and next valid transaction after each fault; verify exact write count and no stale session data |

Cortex-M0+ does not guarantee a DWT cycle counter; use an available timer or external instrument without conflicting with motor resource ownership. Worst observed time is not a proved WCET. Set numerical latency, CPU, stack and queue budgets from actual board scheduling, clock tolerance, application deadlines and measured margins before production acceptance. No fabricated device thresholds.

For each run record board and silicon revision, both repository SHAs, toolchain/version/flags, configuration macros, firmware MAP/AXF, baud/parity/stop bits, clock/IRQ settings, test tool/version/seed/count, raw host logs, MCU diagnostic snapshots, scope traces with sample rate and uncertainty, observed limits and PASS/FAIL with unresolved issues.

## Software evidence and resource baseline

| Verification | Result |
| --- | --- |
| Host GCC/Clang, sanitizer matrix, Doxygen | PASS |
| Static analysis and coverage | GCC line >=96.06%; LLVM raw >=94.62%, adjusted >=95.44%; branch >92.9% in six cells |
| Initial fuzz campaigns | 2,900,000 executions; 16,737 initial seed replays (not unique) |
| Cross architecture | 35 builds, seven targets; 63 QEMU Linux functional runs including big-endian s390x |
| AVR int16 / size_t16 runtime | 21 functional images and 30 supervisor controls PASS under simavr |
| Linked resources | 33 images; 21 baseline flash/static RAM gates; 27 accounting/gate unit-test invocations PASS |
| CRC benchmark | 12 images, 3072 timed calls on simulated AVR PASS |
| Independent client | libmodbus 3.1.10 TCP and RTU PTY PASS; PTY is not a physical UART |

Measured linked Flash payload (bytes, includes synthetic baseline; GCC -Os, section GC, no LTO):

| Configuration | AVR | Cortex-M0+ | Cortex-M4 |
| --- | ---: | ---: | ---: |
| baseline | 262 | 2 | 2 |
| bitwise | 5246 | 3204 | 2952 |
| nibble | 5314 | 3236 | 2992 |
| byte | 5750 | 3704 | 3460 |
| RTU-only bitwise | 3946 | 2580 | 2312 |
| MBAP-only | 3486 | 2088 | 2160 |
| dual bitwise + RTU port | 7546 | 4460 | 4140 |

For ARM, dual Core context 108 B, RTU-only Core 100 B, dual RTU adapter 188 B, RTU-only adapter 180 B. The adapter includes its Core. Example RTU-only allocation: 180 + 256 RX + 256 TX + 2*260 event tokens = 1212 B; dual build with the same RTU buffers uses 1220 B for that port alone. USB context, assembly, staging and existing driver storage are additional. Queue size is an example, not a proved minimum. Largest reported individual compiler frame for dual + port: 128 B M0+, 136 B M4, 61 B AVR; not total stack. AVR CRC lookup tables occupy 32/512 B initialized RAM; ARM tables reside in flash. AVR simulated incremental CRC cost ~126/77/23 cycles per byte for bitwise/nibble/byte, not STM32 timing. See [Phase 7E–7F report](docs/phase-7ef-review.md) for all measurements, test commands, raw run links and limits.

Remaining release gates: full hardware qualification and simultaneous-transport HIL, firmware memory/stack and scheduling validation, evolved fuzz corpus independent replay, release/license decision. No universal protocol conformance, electrical qualification, security certification or product safety claim.

## Engineering reports

- [Phase 0 architecture](docs/phase-0-contract.md), [Phase 1 API](docs/phase-1-contract.md), [Phase 2 CRC/PDU](docs/phase-2-report.md), [Phase 3 RTU](docs/phase-3-report.md), [Phase 4 reference adapter](docs/phase-4-review.md), [Phase 5 MBAP/TCP](docs/phase-5-review.md).
- Phase 6: [reset barrier](docs/phase-6a-review.md), [mixed transports](docs/phase-6b-review.md), [socket faults](docs/phase-6c-review.md), [session reuse](docs/phase-6d-review.md), [USB model](docs/phase-6e-review.md), [final matrix](docs/phase-6f-review.md).
- Phase 7: [CI/Doxygen](docs/phase-7a-review.md), [analysis/coverage](docs/phase-7b-review.md), fuzz [CRC](docs/phase-7c1-review.md), [PDU](docs/phase-7c2-review.md), [RTU](docs/phase-7c3-review.md), [MBAP](docs/phase-7c4-review.md), [Server](docs/phase-7c5-review.md), [cross architecture](docs/phase-7d1-review.md), [AVR runtime](docs/phase-7d2-review.md), [Flash](docs/phase-7e1-review.md), [resources/interoperability](docs/phase-7ef-review.md).

## References

- [Official Modbus specifications](https://www.modbus.org/modbus-specifications): Application Protocol V1.1b3, Serial Line Guide V1.02 and TCP/IP Messaging Guide V1.0b.
- [STM32G0x1 documentation](https://www.st.com/en/microcontrollers-microprocessors/stm32g0x1/documentation.html): RM0444, DS13560 and applicable current errata; check exact silicon.
- [THVD1450 datasheet](https://www.ti.com/product/THVD1450), [existing THVD1450 driver](https://github.com/sajjadiam/thvd1450-driver).
- [USB-IF CDC specifications](https://www.usb.org/documents?search=CDC), [libmodbus reference](https://libmodbus.org/reference/), [GCC stack-usage options](https://gcc.gnu.org/onlinedocs/gcc/Developer-Options.html).

## License

Not yet selected. Do not assume a distribution license.
