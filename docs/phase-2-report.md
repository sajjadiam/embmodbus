# Phase 2 - CRC and PDU implementation / host verification

Baseline: approved Phase 1 commit `58396007df4e7ef90ea3b5f31a18a4c15a8f7bb5`.
The two public headers are unchanged. This is a partial implementation, not a usable RTU/TCP server release.

## Implementation

- Private incremental CRC16/MODBUS: bitwise, nibble table, byte table. Only selected backend compiled; absent with RTU disabled. Caller supplies a valid span of at most 256 bytes per internal call. NULL is valid only for zero length.
- Private bytewise big-endian word codec shared with future Client implementation.
- Server-only PDU prepare/execute split: no application callback in prepare, exact worst-case PDU capacity before execute, one bounded callback per admitted request, direct register views into RX/TX. Response buffer must not overlap input. The orchestration layer must enforce single execution; the private plan is not a replay token.
- FC03/04/06/16 (0x10), compile-time function selection, protocol exceptions 01/02/03/04, range and shape checks. No callback on protocol-invalid requests. RTU broadcast read/invalid write is ignored; valid broadcast write has no response. MBAP Unit ID 0 is not broadcast. Invalid request FC 0 and response-range FC >= 128 are dropped as a local defensive policy. Missing or invalid model callback result maps to exception 04; application owns atomic write commit and coherent reads.
- Read bytes are cleared before calling the data model. No implicit large payload buffer or dynamic allocation in protocol source. Host tests use allocation for exact-size ASan input/output checks only.
- CMake builds partial `embmodbus_protocol` static target, not a complete library implementing all declarations. Use `-DBUILD_TESTING=OFF` for library-only/cross builds; do not use host sanitizer flags for bare metal.

## Reproduction

```
cmake -S . -B build -DCMAKE_C_COMPILER=gcc -DEMBMODBUS_SANITIZE=ON
cmake --build build
ctest --test-dir build --output-on-failure
bash tests/run_matrix.sh
```

CMake option `EMBMODBUS_CRC_MODE=0/1/2` propagates the approved public configuration macro consistently. Other build options use `EMBMODBUS_ENABLE_<feature>`.

## Executed host results

Environment: Linux x86_64; GCC 14.2.0, Clang 17.0.0, CMake 3.31.6. Strict C11 warnings as required, `-Werror`, ASan and UBSan enabled in every matrix run. Final matrix after all code/test changes: 16/16 CTest runs passed, zero reported sanitizer errors. Initial strict build caught signed promotion in the test oracle; fixed before final matrix.

| Configuration | GCC | Clang |
| --- | --- | --- |
| Default / bitwise | PASS | PASS |
| Nibble | PASS | PASS |
| Byte | PASS | PASS |
| RTU only | PASS | PASS |
| MBAP only (CRC absent) | PASS | PASS |
| Read only, diagnostics off | PASS | PASS |
| Write only | PASS | PASS |
| All four FCs disabled | PASS | PASS |

Tests include known CRC vectors, 4096 deterministic differential cases with independent MSB-first polynomial reference per RTU-enabled run, incremental CRC splits, four FCs, maximum quantity, address boundary, malformed lengths/counts, exceptions, output canaries, callback capacity admission, model failure, broadcast and disabled functions. Each matrix run also checks 65,280 FC-byte/length combinations (256 * 255) with deterministic payload bytes and exact-size allocations. These are input cases in one CTest test, not separate CTest tests or exhaustive coverage of every payload.

## Host object measurements (not MCU resource estimates)

GCC 14.2.0 x86_64 `-std=c11 -Os -fstack-usage`, no sanitizer. `size -A` on CRC objects: bitwise .text=52/.rodata=0; nibble .text=56/.rodata=32; byte .text=42/.rodata=512 bytes. All CRC objects have .data=.bss=0 and static stack report 8 bytes. PDU prepare 16 bytes, execute 48 bytes, each public register view helper 8 bytes of compiler-reported static stack (excludes application callback stack). These are host object/stack reports, not linked Flash/RAM, WCET, or performance claims. On Harvard targets const table placement is linker/toolchain dependent.

## Evidence and open items

Application Protocol V1.1b3 sections 6.3, 6.4 and 6.12 indexed official excerpts checked; CRC appendix parameters rechecked against official Serial Line V1.0 indexed excerpt, and V1.02 is the target baseline. Full PDF access for Application and Serial V1.02 failed again; no complete standards review or formal conformance claimed. Official index: https://www.modbus.org/modbus-specifications. No external library code copied.

Not yet implemented/tested: RTU/MBAP framers, server public lifecycle, TX reserve/publish integration, session reset, actual Modbus TCP, physical RS485, Client, independent peer interoperability, cross-architecture build or hardware WCET. PDU capacity rejection is not a complete backpressure/replay test. No guarantee of bounded application callback execution can be made by this module alone. The approved macro validation treats unknown preprocessor identifiers as zero under C preprocessor rules; tightening that would require a public configuration review. Library license remains open.
