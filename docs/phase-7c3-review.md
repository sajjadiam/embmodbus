# Phase 7C.3 — RTU framing and ordered event sequence fuzzing

Baseline: 0ad2373a768354060441836e38b3c3579e9c86d9
Tested candidate: 9d42060cf05a8a4a90052c7476fc5782251f624a

## Design

The isolated fuzz_rtu target uses the existing libFuzzer/ASan/UBSan
infrastructure. It requires RTU and FC06 enabled. Each accepted input
contains five bytes of public-server scenario controls followed by an
event sequence. Input length is bounded to 5..1024 bytes; the sequence
interpreter processes at most 128 commands.

The neutral framer oracle represents synchronization, inter-character
gap, completion and accumulated length independently of the production
state enum. It checks status, consumed prefix, state, length, all 256
bytes of RX storage, and the framing diagnostic counters after each
operation. The event grammar includes raw bytes, GAP15, GAP35, RX fault,
owner retirement of a completed frame, independently generated valid or
CRC-damaged ADUs, empty feed and seal comparison. Retirement acts only
on the neutral framer's owner-supplied state and length, not on private
public-server context fields. The independent non-reflected MSB-first
CRC reference uses polynomial 0x8005 and bit reversal; frame validation
compares the computed CRC against received low-byte-first bytes rather
than calling the production CRC. A forced fresh epoch at the end checks
recovery and preservation of pending data.

The public API scenario uses a fresh RTU server and FC06. It checks
initial unsynchronized input, three damage modes (CRC error, illegal gap
and pending RX fault), recovery, request fragmentation, unicast/broadcast/
foreign-unit policy, exact response echo and independent CRC, reservation
WAIT before model execution, and no repeated write upon a further
service call. No transport fault is injected by this public scenario;
the full transport lifecycle is deferred to Phase 7C.5.

The generator creates 15 event sequences crossed with three address
classes, three damage modes and three split positions (405 seed files).
Sequences include short frames, maximum-length frames, oversize feed,
260-byte consumption cap, cumulative overflow, pending input and seal
boundaries. Each of the three CRC modes replays all seeds before a
200000-run campaign with seed 12345, max_len 1024, timeout 5 seconds,
RSS limit 1024 MB and fatal sanitizer settings.

## Remote verification — 2026-12-04

[Fuzzing Run 5](https://github.com/sajjadiam/embmodbus/actions/runs/47346964643)
passed all ten jobs (three CRC, four PDU and three RTU). All three RTU
logs were checked individually for 405 initial seed file executions,
200000 executed units, FUZZ_RTU_PASS and successful artifact upload.

| CRC | Job ID | Executions | Seed replays | cov | ft | Final corpus | Peak RSS MB | Artifact ID |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bitwise | 145089076520 | 200000 | 405 | 191 | 744 | 193 | 141 | 15846699714 |
| nibble | 145089076669 | 200000 | 405 | 190 | 736 | 183 | 136 | 15847978061 |
| byte | 145089076523 | 200000 | 405 | 190 | 732 | 187 | 136 | 15848112722 |

Total: 600000 campaign executions plus 1215 initial seed replays.
No crashes, oracle mismatches, invariant violations or sanitizer errors
were reported. Counts are invocations, not unique or accepted inputs.
cov and ft include harness instrumentation, not production coverage
percentages. RSS is host process usage, not MCU memory consumption.

[Production Analysis Run 12](https://github.com/sajjadiam/embmodbus/actions/runs/47346964886)
passed 6/6 jobs. [Host Verification Run 14](https://github.com/sajjadiam/embmodbus/actions/runs/47346964823)
passed 21/21 jobs. Regression and earlier fuzz job conclusions were
checked; their individual logs were not re-read. Total: 37/37 jobs.

## Reproduction

    bash tests/run_fuzz_rtu.sh 0 /tmp/rtu-bit 200000
    bash tests/run_fuzz_rtu.sh 1 /tmp/rtu-nibble 200000
    bash tests/run_fuzz_rtu.sh 2 /tmp/rtu-byte 200000

Use new output directories. For direct replay, rebuild fuzz_rtu with
the same CRC mode and compiler and pass a retained input file.

References:
- Modbus Serial Line Protocol and Implementation Guide V1.02:
  https://www.modbus.org/modbus-specifications
- https://llvm.org/docs/LibFuzzer.html

## Limitations and closure

The oracle checks ordered software events, not physical UART silence
detection, real timer accuracy, ISR concurrency or RS485 electrical
behavior. The public-server scenario covers FC06 and modeled WAIT,
not arbitrary lifecycle sequences or every function code. Finite
campaigns and a separate oracle do not prove conformance or absence
of defects. Artifact uploads succeeded; archive contents were not
independently downloaded and inspected. Retention is 14 days.

The production C files and headers are unchanged. Phase 7C.3 is
accepted within this software framing and FC06 recovery scope.
Next: Phase 7C.4 MBAP fragmentation and stream assembly, including
coalesced frames, header/length validation and assembly timeout wrap.
