# Phase 6B — Mixed RTU/TCP integration

Baseline: 81605b20b480c390e2e68b1b0408feef9c2fd09b.

## Design

No production source or public header changes. Add one host integration test, tests/test_mixed.c, registered with CTest only when both optional reference adapters are built. Two independent RTU contexts with fake board TX ownership and two actual IPv4 loopback TCP connections use a common two-word application model through four distinct bindings. The model uses a serialized owner and checks callback identity and non-reentry. FC16 writes validate both words before committing them; FC03 reads take a coherent snapshot in one callback. The 125-register boundary test returns a synthetic repeating pattern; it is not an application register-map example.

The application owns the round-robin scheduler and shared-model serialization. No global manager, core lock, heap allocation, or internal scheduler is introduced. Separate buses and connections have separate RX/TX storage. Request frames are encoded independently, including a test CRC implementation and MBAP headers with the same transaction ID on both TCP connections. Wire fields and limits follow the existing Phase 0/1 contracts, Modbus Application Protocol V1.1b3, Serial Line Guide V1.02 and TCP Messaging Guide V1.0b. No fresh full-PDF review was performed for this test-only stage.

## Coverage

- RTU FC16 updates are visible through TCP FC03.
- TCP FC16 updates are visible through RTU and TCP FC03.
- Both words and exact response bytes are checked; disabled functions return illegal-function exceptions and must not invoke application callbacks.
- With RTU A holding its TX buffer and an old request queued, RTU B and both TCP connections make progress. Every service call is checked for at most one callback of its own binding, at most three RTU RX tokens consumed, and at most 64 TCP TX bytes advanced when sending.
- RTU TX data stays immutable while owned by the fake board. The Phase 6A reset barrier drops the stalled instance's old request without replay or changing the other RTU TX ownership or shared model.
- Concurrent outstanding TCP responses include a 259-byte FC03 ADU and a short response, with independently checked transaction and unit identity.

## Verification

All 19 baseline build/test files were checked against Git blob hashes. Final tested blobs:

- CMakeLists.txt: e42bf1cbd9f16f86d52269116571b040c441adfc
- tests/test_mixed.c: c278b5252d034bc3bfea65a6dd62c18cb609dcb4

The existing tests/run_matrix.sh completed with exit 0: GCC 14.2 and Clang 17, strict C11 and ASan/UBSan, all 16 configurations passed. There were 88 CTest invocations including four disabled-mode stubs. Functional runs: 16 protocol, 14 RTU lifecycle, 14 RTU port, 14 MBAP lifecycle, 14 TCP loopback and 12 mixed transport. No sanitizer errors reported. See phase-6b-matrix.log for the actual full CTest transcript.

## Limitations and next work

The scheduler demonstrates independent progress in this finite workload; no hard real-time latency or universal fairness proof is implied. RTU hardware/IRQ timing is simulated, sockets use Linux loopback, and all callbacks run under one owner. This is not a multithreaded synchronization stress test. Host test socket setup and small request sends are blocking test-harness operations, not runtime adapter operations. Deterministic kernel short-send, EAGAIN/EINTR, connection faults, broader stale-session testing, physical RS485, Doxygen generation and formal conformance remain open. Next: Phase 6C deterministic TCP fault injection.
