# Phase 6C — Deterministic TCP fault injection

Baseline: 8febacea3af379e5b85d9042904fc1353c50b4b6.

## Design

Add tests/test_tcp_fault.c and a host CTest target using GNU-compatible linker wrapping of send and recv. Real IPv4 loopback descriptors are used for setup, attach and close; only the data-path syscall results and bytes are scripted. The wrapper asserts descriptor identity, syscall flags, request size, exact TX pointer/cursor and the expected call count. The single-threaded test harness has private mutable script state; this is not part of the production library. No production source, API, ABI, or context layout change.

The syscall behavior follows Linux send(2) and recv(2) contracts (https://man7.org/linux/man-pages/man2/send.2.html and https://man7.org/linux/man-pages/man2/recv.2.html). Linker wrapping uses the GNU ld --wrap mechanism (https://sourceware.org/binutils/docs/ld/Options.html). A GNU-compatible linker is required for this optional host test; the compiler-ID guard alone does not establish support by every linker.

## Coverage

- Fragmented MBAP header and body, RX EAGAIN/EWOULDBLOCK and EINTR before admission.
- Positive short sends, transient TX EAGAIN/EWOULDBLOCK and EINTR, unchanged cursor and immutable TX contents during retry.
- Exact FC06 echo or disabled-function exception; maximum FC03 read response (259-byte ADU) transmitted in bounded short writes.
- Peer EOF and ECONNRESET before a complete request: no write callback.
- EPIPE before any response bytes are accepted, ECONNRESET and zero progress after partial TX: terminal transport fault, no internal replay and no execution of a second staged request.
- Assembly deadline across unsigned timer wraparound; transient receive errors do not extend it.
- Terminal faults close the descriptor and invalidate staged RX, TX ownership and parser state. Subsequent service reports session lost without model callbacks.
- At most one data syscall and one model callback per tested service call; data syscall size at most 64 bytes.

## Verification

The 21 unchanged build/test files match baseline Git blob hashes. Final tested blobs:

- CMakeLists.txt: 9131045511aa08bf4daa1e47ea914c89d2945bdf
- tests/test_tcp_fault.c: a089b3d74fa3dc8c7d67efc16923b254a93049db

GCC 14.2, Clang 17, GNU ld 2.44, strict C11 and ASan/UBSan: all 16 configurations passed, matrix exit 0. There were 102 CTest invocations including four disabled-mode stubs. Functional runs: 16 protocol, 14 RTU lifecycle, 14 RTU port, 14 MBAP lifecycle, 14 TCP loopback, 12 mixed transport and 14 TCP fault. No sanitizer errors reported. See phase-6c-matrix.log for the complete actual test transcript.

## Limitations and next work

This deterministic test models syscall outcomes, not real kernel congestion, packet loss or timing; the existing real loopback tests remain complementary. EAGAIN and EWOULDBLOCK may be aliases on Linux. No exactly-once guarantee across client retries or reconnects is implied: a write committed before connection loss can remain committed even if the client never receives a response. No WCET, multithreaded synchronization, physical RS485 or formal conformance claim. No new full standards-PDF review was performed for this test-only stage. Doxygen generation remains open.

Next: Phase 6D instance isolation and session recovery, including reuse of connection storage across disconnect/reconnect, stale RX/TX fencing and independent progress under faults.
