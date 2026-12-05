# embmodbus

A portable, non-blocking Modbus Client & Server library for embedded systems, written in C11. Development is Server-first.

## Project status

Architecture and Server-first public headers approved. Phase 2 implements and host-tests the three CRC backends and register-function PDU core. Phase 3 implements RTU framing and the portable RTU Server lifecycle, with host tests of ordered timing events and transport backpressure. Phase 4A adds an approved optional portable RTU reference adapter with host tests and adapter-only ARM/RISC-V object builds. Phase 5 adds approved MBAP framing, shared RTU/MBAP server execution and an optional Linux non-blocking TCP reference adapter, tested over real IPv4 loopback sockets. The actual STM32G0 board driver, physical RS485 validation, USB hardware binding, third-party interoperability and Client remain open. No complete protocol conformance or physical-layer validation is claimed. See [Phase 0](docs/phase-0-contract.md), [Phase 1](docs/phase-1-contract.md), [Phase 2 results](docs/phase-2-report.md), [Phase 3 results](docs/phase-3-report.md), [Phase 4A reference port](docs/phase-4-review.md), and [Phase 5 results](docs/phase-5-review.md) ([test log](docs/phase-5-matrix.log)).

Phase 6A fixes the RTU adapter reset barrier and adds a regression test with queued old RX and in-flight TX. All 16 host compiler/configuration runs passed. See [Phase 6A review](docs/phase-6a-review.md) and [matrix output summary](docs/phase-6a-matrix.log). Phase 6B validates two RTU instances and two IPv4 loopback TCP connections using one serialized shared register model, including cross-transport reads and writes and independent progress under RTU TX backpressure. See [Phase 6B review](docs/phase-6b-review.md) and [full matrix log](docs/phase-6b-matrix.log). Phase 6C verifies deterministic TCP socket-result fault injection, bounded I/O, TX ownership, assembly deadlines and prevention of internal write replay, with no production hooks. See [Phase 6C review](docs/phase-6c-review.md) and [full matrix log](docs/phase-6c-matrix.log). Phase 6D verifies TCP session recovery with reused context, buffers, descriptor number and transaction ID, including independent progress of another connection. See [Phase 6D review](docs/phase-6d-review.md) and [matrix log](docs/phase-6d-matrix.log). Phase 6E documents the project-specific USB CDC ACM MBAP integration and recovery contract and validates its host-side ownership model against the actual MBAP core. See [USB binding contract](ports/usb/README.md), [Phase 6E review](docs/phase-6e-review.md) and [matrix log](docs/phase-6e-matrix.log). A real USB driver and physical USB validation remain open. Phase 6F closes the scoped host verification of Phase 6, including a Release-build test assertion fix, header checks, the 16-configuration sanitizer matrix and four supplementary configurations. See [final Phase 6 review](docs/phase-6f-review.md), [matrix log](docs/phase-6f-matrix.log) and [supplementary log](docs/phase-6f-extra.log). Phase 7A adds a shared local/CI host matrix, actual socket-linker capability detection and strict Doxygen header documentation tooling. See [Phase 7A review](docs/phase-7a-review.md). Phase 7A is closed: [GitHub Actions Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47156762871) passed all 20 host cells and the strict Doxygen generation job. Phase 7B establishes production static analysis and measured coverage in a [six-cell CI workflow](https://github.com/sajjadiam/embmodbus/actions/runs/47161840247). Phase 7B is closed within the host analysis scope: [Production Analysis Run 6](https://github.com/sajjadiam/embmodbus/actions/runs/47333888883) passed all six enforced coverage/analyzer gates, and [Host Verification Run 8](https://github.com/sajjadiam/embmodbus/actions/runs/47333888882) passed all 21 jobs. GCC line coverage is at least 96.06%; LLVM raw line coverage is at least 94.62%, or 95.44% after the explicitly documented non-executable switch directive adjustment. Branch coverage exceeds 92.9% in all six configurations. See [Phase 7B review](docs/phase-7b-review.md) for counts, limitations and the gate policy. Phase 7C.1 adds isolated Clang/libFuzzer infrastructure and differential CRC verification. [CRC Fuzzing Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47335880530) completed 300,000 fuzz executions and 36 initial seed replays across the three backends, with no reported failures. See [Phase 7C.1 review](docs/phase-7c1-review.md). Phase 7C.2 adds a specification-driven PDU validation/execution oracle. [Fuzzing Run 3](https://github.com/sajjadiam/embmodbus/actions/runs/47345652655) verified 800,000 PDU campaign executions and 7,488 seed replays across four feature configurations, with no reported mismatches or sanitizer failures. See [Phase 7C.2 review](docs/phase-7c2-review.md). Phase 7C.3 verifies RTU framing and ordered event sequences with an independent CRC and semantic state oracle, plus public-server FC06 recovery scenarios. [Fuzzing Run 5](https://github.com/sajjadiam/embmodbus/actions/runs/47346964643) completed 600,000 RTU campaign executions and 1,215 seed replays across all three CRC backends without reported failures. See [Phase 7C.3 review](docs/phase-7c3-review.md). Phase 7C.4 verifies MBAP stream assembly, deadline wraparound and public-server session recovery with an independent byte-wise oracle. [Fuzzing Run 7](https://github.com/sajjadiam/embmodbus/actions/runs/47381514472) completed 600,000 MBAP campaign executions and 2,160 seed replays across three configurations without reported failures. See [Phase 7C.4 review](docs/phase-7c4-review.md). Phase 7C.5 verifies interleaved RTU/MBAP server transactions, shared register consistency, transport ownership, failure admission and recovery. [Fuzzing Run 9](https://github.com/sajjadiam/embmodbus/actions/runs/47481096647) completed 600,000 server campaign executions and 5,838 initial seed replays across all three CRC backends without reported failures; all 43 candidate CI jobs passed. See [Phase 7C.5 review](docs/phase-7c5-review.md). The scoped host fuzz campaigns are complete; independent replay of evolved corpora has not been performed. Phase 7D.1 verifies 35 cross-build configurations across seven targets and 63 foreign-architecture test executions on ARM, RV64 and big-endian s390x under QEMU user mode. [Cross Architecture Run 3](https://github.com/sajjadiam/embmodbus/actions/runs/47486082666) and all 43 regression jobs passed. See [Phase 7D.1 review](docs/phase-7d1-review.md). Phase 7D.2 executes the existing applicable portable test suites on an emulated ATmega2560 with 16-bit int, size_t and pointers. [AVR Runtime Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47497267275) passed 21 functional firmware executions and 30 supervisor controls across five configurations; all 55 candidate CI jobs passed. See [Phase 7D.2 review](docs/phase-7d2-review.md). Phase 7E records linked flash, static RAM, ABI context sizes, compiler stack frames and isolated simulated AVR CRC measurements; Phase 7F verifies independent libmodbus TCP and PTY RTU transactions. All 60 CI jobs passed on the measured commit. See [Phase 7E.1](docs/phase-7e1-review.md) and [Phase 7E–7F review](docs/phase-7ef-review.md). Next milestone: STM32G0 hardware driver and physical RS485 validation. Physical MCU validation remains open. Release readiness is not claimed. Phase 4B hardware validation remains open.

## Design goals

- Support bare-metal microcontrollers and RTOS-based systems.
- Keep the protocol core independent of hardware, HAL, operating systems, and networking stacks.
- Use caller-owned memory and explicit per-instance contexts, without dynamic allocation or mutable global state in the core.
- Provide bounded, non-blocking runtime operations with predictable RAM and stack usage.
- Handle transport backpressure, buffer ownership, session recovery, and write side effects explicitly.
- Keep application-specific register maps, access control, and hardware logic outside the protocol core.

## Planned protocol support

| Transport | Framing |
| --- | --- |
| RS-485 half-duplex | Modbus RTU |
| Ethernet / Wi-Fi | Modbus TCP (MBAP) |
| USB CDC ACM | MBAP over a byte stream, without TCP/IP |

The initial hardware validation target is the STM32G0B1CBT6 using RS-485. The library architecture is not restricted to STM32 or RS-485.

Initial server function codes:

| Decimal | Hex | Function |
| --- | --- | --- |
| 3 | `0x03` | Read Holding Registers |
| 4 | `0x04` | Read Input Registers |
| 6 | `0x06` | Write Single Register |
| 16 | `0x10` | Write Multiple Registers |

Client is part of the planned architecture and will be developed after the Server milestone is validated. No Client API or implementation is available yet.

## Planned architecture

- **Shared protocol core:** PDU codecs, common validation and wire helpers.
- **Server:** request dispatch, data model access and response generation.
- **Client (future):** request generation, response validation and transaction management; independent role context.
- **RTU framer:** addressing, CRC, frame boundaries, and timing.
- **MBAP framer:** header validation, stream parsing, and transaction identifiers.
- **Transport adapters:** non-blocking I/O, buffer ownership, backpressure, and transport lifecycle.
- **Data model interface:** application-defined register access, consistent reads, and full write validation before commit.

Server-first public headers and memory, execution and transport contracts are approved for implementation; later API changes require review.

## Validation plan

Host builds with GCC and Clang, unit and integration tests, sanitizers, fuzzing, protocol interoperability checks, and hardware validation on the initial target. Embedded resource usage and timing will be measured rather than assumed.

## References

- [Official Modbus specifications](https://www.modbus.org/modbus-specifications): Application Protocol V1.1b3, Serial Line Guide V1.02, and TCP/IP Messaging Guide V1.0b.
- [STM32G0x1 documentation](https://www.st.com/en/microcontrollers-microprocessors/stm32g0x1/documentation.html): reference manual, device datasheet, and errata.

## License

Not yet selected.
