# Phase 7C.4 — MBAP stream assembly and session recovery fuzzing

Baseline: 12913f964ab4e50d85bffb558e8ce6c41237e01c
Tested candidate: e2f97a4cd21b4f5fcffa357a51d70ec6d8200b5d

## Design

The isolated fuzz_mbap target requires MBAP and FC06. It uses the
existing libFuzzer/ASan/UBSan infrastructure. Each accepted input is
10..1024 bytes: ten public-server scenario controls followed by an
event sequence of at most 128 commands.

The neutral framer oracle assembles one byte at a time rather than
using production block append. It checks status, consumed prefix,
state, accumulated and expected lengths, assembly start timestamp,
all 260 bytes of RX storage and enabled diagnostic counters after
each operation. The reference clock is monotonic uint64_t; production
receives its low 32 bits. Timeout classes include 1, short variable
values and INT32_MAX microseconds. The sequence checks timeout at
the deadline, before and after it, wraparound, zero-length feed,
pending ADU immunity to assembly timeout, header and length faults,
retirement and owner reset. It does not call the private feed API
on a faulted session, respecting the documented owner precondition.
Sealing is compared byte-for-byte against an independent header
constructor with untouched tail bytes checked.

The public FC06 server scenario rejects invalid PID or length, or
an expired partial assembly through feed/service. It verifies
session fencing until reset, then admits two coalesced requests
with arbitrary split, unit ID, address and value. The same TID is
used for both requests; TID is not a deduplication key. It checks
exact echoed ADUs, callback metadata, transport reservation WAIT
before write, no replay on a repeated service, preservation of the
unconsumed second ADU and diagnostics where enabled. Reset represents
a fresh transport epoch; the caller must actually fence stale bytes.

CMake fuzz-target eligibility is now per framer instead of requiring
RTU for all fuzz builds. The three MBAP configurations are dual
(RTU/TCP/diagnostics enabled), mbap (RTU disabled), and stream-only
(RTU/TCP/diagnostics disabled). All enable MBAP and FC06. TCP here
is a compile-time feature, not an actual socket adapter test.

The generator crosses 20 event sequences, four damage modes, three
timeout classes and three unit/split choices (720 initial files).
Each configuration replays all seeds before 200000 executions with
seed 12345, max_len 1024, timeout 5 seconds, RSS limit 1024 MB,
and fatal ASan/UBSan settings.

## Remote verification — 2026-12-04

[Fuzzing Run 7](https://github.com/sajjadiam/embmodbus/actions/runs/47381514472)
passed all thirteen jobs (three CRC, four PDU, three RTU and three MBAP).
All three MBAP logs were independently checked for 720 seed file
executions, 200000 executed units, FUZZ_MBAP_PASS and artifact upload.

| Configuration | Job ID | Executions | Seed replays | cov | ft | Final corpus | Peak RSS MB | Artifact ID |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| dual | 145210591525 | 200000 | 720 | 185 | 671 | 233 | 142 | 15865180364 |
| mbap | 145210591725 | 200000 | 720 | 182 | 669 | 238 | 141 | 15864096405 |
| stream-only | 145210591523 | 200000 | 720 | 176 | 631 | 215 | 142 | 15864121173 |

Total: 600000 campaign executions plus 2160 initial seed replays.
No crashes, oracle mismatches, invariant violations or sanitizer
errors were reported. Counts are invocations, not unique or accepted
inputs. cov/ft include harness and oracle instrumentation and are not
production coverage percentages. RSS is host process usage, not MCU RAM.

[Production Analysis Run 14](https://github.com/sajjadiam/embmodbus/actions/runs/47381514470)
passed 6/6 jobs. [Host Verification Run 16](https://github.com/sajjadiam/embmodbus/actions/runs/47381514515)
passed 21/21 jobs. Regression and prior fuzz job conclusions were checked;
their individual logs were not re-read. Total: 40/40 jobs.

## Reproduction

    bash tests/run_fuzz_mbap.sh dual /tmp/fuzz-mbap-dual 200000
    bash tests/run_fuzz_mbap.sh mbap /tmp/fuzz-mbap-only 200000
    bash tests/run_fuzz_mbap.sh stream-only /tmp/fuzz-stream 200000

Use new output directories. For direct replay, rebuild fuzz_mbap
with the same feature configuration and compiler and pass an input file.

References:
- Modbus Messaging on TCP/IP Implementation Guide V1.0b:
  https://www.modbus.org/modbus-specifications
- Project MBAP assembly and transport contracts in the existing headers.
- https://llvm.org/docs/LibFuzzer.html

## Limitations and closure

The clock oracle assumes the project's bounded observation interval
and cannot establish correct behavior for unobserved full clock cycles.
The public scenario covers FC06 and modeled backpressure, not arbitrary
transport failures. Stream-only is evidence of software independence
from TCP/RTU, not validation of physical USB CDC. Finite fuzzing is not
formal conformance. Uploaded artifact contents were not independently
downloaded and inspected; retention is 14 days.

No production C or header changes. Phase 7C.4 is accepted in the stated
host software scope. Next: Phase 7C.5 server lifecycle and transport
fault fuzzing, including reservation ownership, abort/publish failures,
reset fences, exactly-once admission and independent instances.
