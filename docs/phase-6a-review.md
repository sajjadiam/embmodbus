# Phase 6A — RTU reset and TX ownership

Baseline: 37b71c30f1db262b0d510fda6450ed4fb9459abb. The project owner approved the three-file recovery barrier patch on 2026-12-03.

## Defect and design

Previously, reset returned WAIT when TX was owned by the board. A subsequent service call could observe TX completion and immediately dispatch stale RX from the old session before a second reset call. A queued valid unicast could therefore acquire a new TX reservation and, when FC06 was enabled, execute another write callback.

Add an owner-only reset_pending flag to the RTU reference port, not the core. Every valid reset entry latches the barrier. Service continues to poll TX once, preserves ownership on WAIT or an invalid completion result, reports transport faults normally and skips all RX processing until explicit reset succeeds. Once TX is quiescent, service can return OK while the barrier remains set; the owner must retry reset. Successful reset clears the old event ring and parser state, clears the fault and barrier, and requires a fresh GAP35. No new lock, busy-wait, heap allocation, core changes or function signature changes. The port context layout changes; rebuild dependent code.

All RX publishers must be fenced by the application before reset and remain fenced until it succeeds; the board must discard stale pending IRQs and provide a fresh wire-level GAP35. The barrier cannot cancel physical TX or guarantee hardware quiescence. It is not a new Modbus wire requirement. Board timing and physical transmission remain governed by the existing Phase 4A contract and the Modbus Serial Line Guide V1.02 (https://www.modbus.org/file/secure/modbusoverserial.pdf). No new full standards-PDF review is claimed.

## Verification

Direct Git access from the build environment failed; the required build inputs were retrieved via the GitHub connector, reconstructed byte-for-byte, and checked against Git blob hashes. The approved patch applied cleanly and the two modified adapter files matched the previously reviewed candidate. The extended test_lifetime queues a second valid ADU before reset, checks that TX completion does not dispatch it, retries service, explicitly finishes reset, supplies a new GAP35 and verifies a fresh request can execute.

With the baseline adapter and the new test linked against the actual core, GCC strict C11 reproduced the failure at test_rtu_port.c:147 (assertion f.owned == NULL, exit 134). The candidate passed the same RTU port test with actual core using GCC 14.2 and Clang 17, strict warnings as errors, ASan/UBSan.

The existing matrix script completed its first 14 configurations before an execution-tool time limit; the last two Clang configurations were rerun with the identical script options. All 16 configurations passed, 76 CTest executable invocations (including four disabled-mode stub invocations); functional runs: 16 protocol, 14 RTU, 14 RTU port, 14 MBAP, 14 TCP loopback. No sanitizer errors reported. See phase-6a-matrix.log for the compact transcript of actual CTest results. The complete raw output was supplied in the review conversation. No physical RS485, Doxygen generation, hardware timing, or complete conformance validation was performed.

## Remaining work

Phase 6 is not complete. Shared register model mixed RTU/TCP integration, multi-instance fault isolation, deterministic TCP short-send/EAGAIN/EINTR injection, session recovery and USB MBAP binding contract remain open. No new scheduler or global manager. Phase 4B hardware remains open.
