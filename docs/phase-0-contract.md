# Phase 0 — Requirements and Architecture Contract

Status: Phase 0 baseline, amended at Phase 1 approval. See [Phase 1 contract](phase-1-contract.md) for the approved Server-first design and future Client architecture.
Scope: portable embedded Modbus Client & Server library, developed Server-first, not a Cortex-M0+ or STM32-specific library.

## 1. References and evidence

- Modbus Application Protocol Specification V1.1b3, sections 4, 6, 7.
- Modbus over Serial Line Specification and Implementation Guide V1.02, sections 2.2–2.5 and CRC appendix.
- Modbus Messaging on TCP/IP Implementation Guide V1.0b (MBAP, transactions, server and connection management).
- Official index: https://www.modbus.org/modbus-specifications
- TCP interoperability resources: https://www.modbus.org/modbus-tcp-toolkit

The official index and indexed Application/Serial excerpts were checked. Full PDF retrieval and page-by-page review were unavailable in this review; complete TCP guide verification and requirements-to-test traceability remain open. No conformance, benchmark or hardware test is claimed. Project constraints below are not requirements imposed by Modbus itself.

## 2. Platform and scope

- C11, 8-bit bytes (CHAR_BIT == 8), exact-width uint8_t/uint16_t/uint32_t and adequate size_t range; reject unsupported targets at build time.
- CPU, endianness, pointer width, alignment, interrupt model and OS independent core. No assumption of native 16/32-bit atomic access, lock-free atomics, compiler extensions, or little endian.
- Target bare metal, RTOS and embedded OS environments, including ARM, RISC-V, Xtensa, AVR, MSP430, compatible PIC toolchains and host platforms. These are portability goals, not verified support claims.
- STM32G0B1CBT6 USART5/RS485 is an initial hardware validation target only. MCU errata, board schematics and transceiver timing belong to its port.
- Initial release: Server, RTU and native Modbus TCP; MBAP over USB CDC is a separate project-specific byte-stream binding. Client is an explicit architectural requirement and a dedicated later implementation milestone after Server verification. Full gateway routing, ASCII and Modbus Security/TLS remain outside the current plan. Do not equate MBAP over USB or RTU over TCP with standard Modbus TCP.
- Core initially supports FC03, FC04, FC06 and FC16 (0x10). Preserve extension paths for FC01/02/05/15/22/23 and device identification; no promise of every public function code in v1.
- No malloc/calloc/realloc/free, mutable global core state, VLA, recursion, blocking I/O, busy waits, or packed-struct wire decoding. Use explicit caller-owned contexts and bytewise encoding with checked arithmetic.

## 3. Protocol invariants

| Rule | Value |
| --- | --- |
| Maximum PDU | 253 bytes |
| Maximum RTU ADU | 256 bytes |
| Maximum MBAP ADU | 260 bytes |
| Register width | 16 bits, high byte first on wire |
| PDU address | zero-based, 0..65535 |
| FC03/04 quantity | 1..125 |
| FC16 quantity | 1..123 |
| RTU unicast address | 1..247 |
| RTU broadcast | 0, valid writes only, no response |
| MBAP protocol ID | 0 |
| MBAP length | 2..254, counts Unit ID and PDU |
| Standard TCP service port | 502, configurable in adapter |

Validate complete frame and PDU shape before data-model callbacks; check address ranges in a sufficiently wide unsigned type. CRC/framing failures and foreign RTU addresses cause no side effects or responses. Distinguish protocol exceptions from runtime/transport status. Unsupported valid request functions produce exception 01 where a response is permitted. Application authorization and engineering units, signedness, scaling and multi-register word order belong to the application. Do not use exception 03 as an unconditional mapping for every application-value rejection.

## 4. Compile-time configuration

One consistent configuration must be applied to all library and consuming translation units. Defaults are provided and invalid values/combinations fail compilation. Names below express proposed configuration intent, not a frozen header.

| Proposed macro | Default | Meaning |
| --- | --- | --- |
| EMBMODBUS_CFG_ENABLE_RTU | 1 | Include RTU framer |
| EMBMODBUS_CFG_ENABLE_MBAP | 1 | Include shared MBAP framer |
| EMBMODBUS_CFG_ENABLE_TCP | 1 | Enable TCP binding/support when building the appropriate adapter |
| EMBMODBUS_CFG_CRC_MODE | BITWISE (0) | 0 bitwise, 1 nibble table, 2 byte table |
| EMBMODBUS_CFG_ENABLE_FC03 | 1 | Read holding registers |
| EMBMODBUS_CFG_ENABLE_FC04 | 1 | Read input registers |
| EMBMODBUS_CFG_ENABLE_FC06 | 1 | Write single register |
| EMBMODBUS_CFG_ENABLE_FC16 | 1 | Write multiple registers |
| EMBMODBUS_CFG_ENABLE_DIAGNOSTICS | 1 | Per-instance diagnostic counters |

TCP requires MBAP. RTU-only and MBAP-only builds must be supported. At least one framer is required for a server build. A PDU-only unit-test build may be separate. Disabled supported-function handlers are not included in the selected build and must follow unsupported-function exception behavior. Compile-time switches select compiled features; runtime instance initialization chooses among available framers and supplies addresses, timeouts, capacities, callbacks and context. More than one transport may run in the same build. No macro may alter a normative wire-format constant. Public context layout, if configuration dependent, must be identical across translation units; rebuild when configuration changes.

### CRC16/MODBUS

All three software implementations are required deliverables, selecting exactly one at compile time for RTU builds:
- Bitwise: 8 bit steps per byte, no lookup table; default for small footprint.
- Nibble lookup: 2 lookup steps per byte, 16 uint16_t entries (32 bytes).
- Byte lookup: 1 lookup step per byte, 256 uint16_t entries (512 bytes).

Tables are immutable; linker placement and actual RAM/flash consumption are target dependent. No runtime dispatch required. All variants must implement the same polynomial 0x8005 (reflected 0xA001), initial 0xFFFF, reflected input/output, xorout 0 and low-byte-first RTU wire order. Check ASCII "123456789" -> 0x4B37. Support incremental CRC across chunks. Hardware acceleration is a future optional extension only after correctness and bounded execution are demonstrated; no hardware dependency in portable core.

## 5. Component responsibilities

- PDU core: protocol decoding, validation, function dispatch, exceptions and response construction; no CRC, serial timing, sockets or hardware.
- RTU framer: address, CRC, frame boundaries, inter-character gap validation, broadcast and resynchronization.
- MBAP framer: header parsing, length/protocol checks, transaction and unit identity, partial and coalesced ADUs.
- Server orchestration: per-instance request lifecycle, admission, data-model call, response publication and reset.
- Transport adapter: non-blocking RX/TX, backpressure, session identity and lifetime, physical or network lifecycle.
- Data model: application-owned register mappings, authorization, consistent multi-register reads and all-or-nothing write validation/commit.

## 6. Memory and ownership contract

Caller owns context, RX storage and TX payload storage, with explicit capacity, alignment and lifetime requirements. No implicit large duplicate ADU arrays. Request bytes remain stable while pending; output storage must not overlap input unless an explicitly proven contract permits it. Response construction should target reserved TX memory directly when contiguous capacity allows it.

TX state: FREE -> FILLING -> READY -> IN_FLIGHT -> FREE.
Reserve exclusively; publish once; abort unused reservations; release only once the transport no longer references payload. No producer mutation after publish. No overwrite of pending data. Failed reservation returns WAIT/BUSY without executing a unicast write. On reset/fault, do not reclaim in-flight memory until cancellation or completion has actually ended transport access.

A reservation guarantees capacity for the entire intended response (including framing and possible exception); ordinary publish must not fail for capacity. Fault/session loss is separate from backpressure. Sizes and queue depths belong to callers/ports, not universal constants. The motor project may use RX SPSC ring 512 bytes and three TX slots of 260 bytes; these are examples, not mandatory allocations. Shared immutable tables are allowed.

## 7. Execution and data consistency

Each service/feed call has an explicit finite processing budget or documented fixed upper bound. Never loop waiting for I/O, locks, time or space. Return consumed input count or equivalent ownership acknowledgment when a stream cannot be fully consumed. Application callbacks must also have bounded non-blocking execution and may not reenter the same instance. Document service latency, callback bounds and scheduler fairness as integration requirements; no unconditional WCET guarantee for arbitrary ports.

One execution owner per instance; ISR publishes bounded events/data only. Cross-context synchronization, DMA visibility and cache maintenance belong to the port. Shared data models across instances require application-provided serialization or arbitration; no assumption that volatile makes synchronization correct. Reads require a coherent snapshot; multi-register writes validate all values and addresses before committing any change. An application unable to honor this contract is not a compatible data model.

Unicast write sequence: validate frame/PDU -> reserve response capacity -> validate application operation -> commit at most once for this admitted request -> construct/publish response -> release request. A pending request records commit state; response retry or service reentry must not repeat the write. Valid RTU broadcast writes execute without TX reservation; no broadcast responses including exceptions. No exactly-once guarantee across externally retried requests or session loss. If failure follows application commit, do not roll back or reexecute implicitly. Motor start/torque authorization, persistence and safe reset are application policy.

## 8. RTU binding

At baud <= 19200, derive t1.5/t3.5 from actual UART character format and baud. Above 19200 use recommended 750 us and 1750 us. Use checked integer arithmetic, documented clock precision and wrap-safe deadlines. A silence > t1.5 followed by another character before t3.5 invalidates the frame; t1.5 expiration alone is not unconditional discard. Establish initial idle and resynchronize after error at a valid frame boundary. Timing events must preserve wire-level ordering; UART IDLE or DMA completion alone is not a sufficient end-of-frame indication. DMA TX complete does not imply last stop bit has left UART; port manages DE/RE, TC and transceiver timing.

Bounded RX storage cannot absorb arbitrary traffic; define explicit overrun/error recovery with no invalid request execution. Standard 8E1/8N2 supported by applicable ports; 8N1 is a documented compatibility option.

## 9. Native Modbus TCP and MBAP byte streams

Native Modbus TCP is a required first-release server capability, not merely a header parser. The portable MBAP implementation is shared with the USB CDC binding. TCP/IP stack, listen/accept/close and actual send/receive belong to external adapters; no socket or lwIP headers in core. Deliver at least one working reference non-blocking TCP adapter (host/POSIX is an initial validation choice) and interoperability test over real TCP. Embedded network-stack adapters can be implemented without core changes.

- TCP normally listens on port 502; adapter may configure another port.
- Validate protocol ID and length before payload access. Never allocate from untrusted length.
- Handle arbitrary fragmentation, coalescing and partial writes. Preserve TID and appropriate Unit ID in responses.
- Per connection/session parser, request state and TX ownership. Connection identity plus transaction ID determines response routing; do not identify requests globally by TID.
- Support multiple concurrent connections with caller-bounded resources, independent parser state and fair service. Initial implementation may serialize requests within one connection while retaining their FIFO order and applying backpressure; no unbounded outstanding transaction queue.
- Direct TCP unit identifier policy is explicit and distinct from gateway routing. RTU broadcast rules must not be inherited by TCP.
- On backpressure stop consumption where possible, maintain unread data, and avoid repeated side effects. Socket partial send retains offset and lifetime; no assumption that one send transfers an entire ADU.
- Incomplete ADU timeout and session reset are explicit, not RTU silence. Invalid MBAP header with no reliable resync boundary fails closed; TCP adapter closes the affected session, USB waits for an explicit stream reset. Old session bytes and pending responses must not be delivered into a new session.
- CRC is RTU only. Ordinary Modbus TCP provides no authentication or encryption; Modbus Security and gateway routing are not part of v1.

## 10. Verification and development gates

Phase 1: review architecture, memory and execution contracts; propose complete headers and configuration before implementation. Define explicit status and error mapping, reset semantics, time interface and callback contracts.

Implementation sequence: CRC/PDU -> RTU framing with fake clock -> initial RS485 hardware port -> shared MBAP and actual TCP adapter/USB binding -> multi-instance/backpressure/session recovery -> resource and interoperability validation.

Host GCC/Clang C11 strict warnings, ASan/UBSan, fuzz and regression tests. Cover CRC all variants, disabled-feature builds, RTU-only, MBAP-only/TCP and combined builds, PDU limits and errors, wraparound, fragmented/coalesced ADUs, partial TX, disconnect/reset, no duplicate write, multi-instance and connection isolation. Compare CRC variants against independent reference; measure code size and timing on representative targets. Include cross-builds for multiple CPU families as toolchains become available, including initial Cortex-M0+ and at least one other architecture. Test native TCP with an independent client and real socket; test physical RTU timing with instruments on first board. Do not equate host tests to hardware or formal conformance.

Open items: complete primary-document page review and traceability; full comparison of existing libraries and licenses; final configuration names, API/ABI, timestamp precision and exception mapping; STM32 USART5/errata and actual board/transceiver; library license; actual compiler and hardware validation. No source code or public headers were introduced in Phase 0. Phase 1 approval records the Server-first public headers and future Client contract separately.
