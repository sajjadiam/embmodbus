# Phase 3 — RTU framer and Server lifecycle

Baseline: 702dd4b1bf5845505e85d13d6225038afd6df2fc (Phase 2).
Public headers and Phase 2 CRC/PDU sources unchanged.

## Implementation

- RTU RX state uses a borrowed internal view (state, used length, caller buffer and optional diagnostics), without dependence on the Server context or role-specific address filtering. The public Server owns one RX buffer and one pending ADU; the view adds no persistent storage.
- Initial/reset state discards input until GAP_35. A GAP_15 event alone does not discard an otherwise valid frame; bytes arriving before GAP_35 invalidate it. GAP_35 also finalizes a frame if supplied directly by a correctly ordered port. RX fault drops uncommitted pending input. Oversized chunks discard the frame and consume at most 260 bytes; do not reinterpret a suffix before a new GAP_35.
- Minimum ADU 4, maximum 256; CRC residue zero over the entire ADU. Address filtering, broadcast handling and PDU validation are Server concerns. Foreign addresses are discarded. Broadcast valid FC06/16 requests execute without TX reservation; broadcast reads and malformed requests have no side effects.
- Unicast: prepare PDU, reserve exact worst-case ADU capacity, execute one callback, seal CRC in place, retire the request, publish once. WAIT before admission changes no application data. Undersized reservation is aborted; publish consumes ownership even on error. Any reserve/publish fault latches SESSION_FAULT (including an illegal WAIT from publish), preventing implicit replay. Reset requires the adapter to fence old RX/TX first. This is not exactly-once across external retries.
- Diagnostic counters: received_frames counts nonempty candidates finalized at GAP_35 (including short/CRC-invalid frames); valid_requests counts admitted protocol-valid supported unicast requests and valid broadcast writes, not necessarily successful application operations. exceptions counts constructed exception responses, published_responses counts successful publications. Discarded gaps/overflow count frame_errors, RX fault counts rx_faults. Diagnostics can be compiled out.
- Integer RTU timing uses ceil(bits * 1500000 / baud) and ceil(bits * 3500000 / baud), using 32-bit operands; 750/1750 us above 19200 baud. Only 10/11 bit character formats are accepted (10-bit compatibility). The port must generate correct ordered wire-silence events, including quantization and start-bit races. RTU core deliberately does not infer silence from now_us. The fake clock tests model event ordering and wraparound, not hardware timer correctness.
- The public lifecycle is implemented for RTU only. MBAP initialization returns INVALID_ARGUMENT until Phase 5, even when the MBAP feature is compiled in. MBAP-only builds remain usable for PDU unit testing; no MBAP/TCP server claimed. Client API remains deferred. No changes to the previously approved public headers.

## Host verification

Executed tests/run_matrix.sh with GCC and Clang, strict C11 warnings as errors, ASan and UBSan. All 16 compiler/configuration runs completed; 16 protocol test executions and 14 actual RTU lifecycle test executions passed; in the two MBAP-only configurations the RTU executable reports disabled rather than testing RTU. No sanitizer errors reported. Test cases include:

- initial idle synchronization, every split point of an eight-byte ADU, t1.5 gap then t3.5, illegal intra-frame gap, CRC corruption, short ADU, oversized chunk, recovery, RX fault dropping pending request;
- ten successive WAIT returns before admission, unchanged application data, one write after reservation, repeated service without replay, feed/gap backpressure, foreign address and broadcast write/read, short reservation abort, fault on reserve/publish, forbidden WAIT on publish, reset and diagnostics;
- FC03/04/06/16 response framing, FC16 maximum 123 registers, FC03 maximum 125 registers, exception on application rejection, unsupported function at exact 256-byte ADU, two independent instances;
- timing at 9600, 19200, 19201, 1 baud, 10/11-bit formats, invalid inputs, simulated unsigned clock wrap; no sleeps or actual UART.

Reproduce: bash tests/run_matrix.sh. Phase 2 differential CRC and PDU regression tests run in the same matrix. Test transport checks CRC residue on publication; independent CRC reference remains in Phase 2 tests.

## Limits and next step

Official reference: Modbus over Serial Line Specification V1.02, section 2.5.1.1 and CRC section, pp. 13–14 (indexed official excerpts checked; direct full PDF retrieval still unavailable). See https://www.modbus.org/modbus-specifications. Full standard review remains open.

The implementation requires correct caller-owned, non-overlapping RX/TX storage, bounded callbacks and ordered single-owner events. Actual wire timing, serial RX overflow policy, DE/RE turnaround, TC vs DMA, bus idle, ISR latency, TX cancellation fencing and application serialization remain port/application obligations. The one-pending-request design cannot absorb unbounded serial traffic. No cross-CPU build, hardware verification, formal conformance, WCET measurement, actual TCP adapter or Client implementation in this phase. Next: Phase 4 hardware-port design and tests, with actual transceiver/schematic and MCU reference/errata verification before selecting UART/DMA capabilities.
