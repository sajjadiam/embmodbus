# Phase 6D — Instance isolation and session recovery

Baseline: 12430b6b27b77421dc0e9d95c0775ba7b8d40659.

## Audit and design

The existing TCP adapter fences staged RX and TX on close, resets the core, and initializes a new logical session at attach. The caller must exclusively own an established descriptor and use inactive port storage. No production code, public header, build configuration or layout change was required by the tested cases. Extend the existing real loopback and deterministic syscall test executables rather than introducing a new runtime layer.

## Coverage

- Two live connections with independent state: partial RX on B survives a connection reset and reconnect on A; partially sent TX on B stays immutable with its cursor unchanged while A faults, closes and reconnects.
- Reuse of the exact old descriptor number, using dup2 when necessary, and the same caller-owned context and buffers without clearing their raw contents.
- Failed attach with invalid core configuration retains descriptor ownership with the caller; idempotent close of the inactive port cannot close that descriptor.
- A write committed before an EPIPE response failure is not replayed; a second staged request is discarded. A new request with the same TID but different unit receives only its own response.
- Explicit close during partial assembly and fresh fragmented request after reattach.
- Selected diagnostic counters start at zero on successful attach; application callback counts persist.
- Real IPv4 loopback: close with a queued response before sending, reconnect using the same storage, verify idle peer has no old response, submit a new write, check exact response bytes and application value, check no extra response.
- Feature-disabled builds verify exception responses without model writes. TCP loopback assertions remain enabled even with NDEBUG.

## Verification

All 23 baseline build/test files matched Git blob hashes. Final tested blobs:

- tests/test_tcp.c: 3e7b799690aa35252867db03d434c3861dd73960
- tests/test_tcp_fault.c: 993f74c593a79aea79194c220ecccf431b933f14

GCC 14.2, Clang 17, GNU ld 2.44, strict C11 and ASan/UBSan. The focused run passed all seven tests. The matrix completed 12 configurations before the execution tool's time limit interrupted a build; the remaining four Clang configurations were rerun with identical CMake options and parallel builds. All 16 configurations passed. 102 CTest invocations including four disabled-mode stubs: 98 functional invocations, including 14 TCP loopback and 14 TCP fault invocations with the new cases. No sanitizer errors reported. See phase-6d-matrix.log for actual output, including interruption and resume.

## Limitations

Logical fencing does not wipe old memory. Single serialized owner remains a precondition. No stale external event or callback may target a reattached context; external scheduler/event lifetime fencing is the application responsibility. No exactly-once guarantee across remote retries or reconnects, and no rollback of committed writes. No concurrent-thread, physical RS485, USB hardware, WCET or formal conformance validation. The loopback test uses small blocking client sends and bounded polling in the harness, not in production. No new full standards-PDF review was performed for this test-only stage.

Next: Phase 6E USB MBAP integration and recovery contract.
