# Phase 7C.2 — PDU validation and execution fuzzing

Baseline: b3a1f6d787a6595453cf9f2375695278642025f3
Tested candidate: 6ac14910db24a70bf31ea5f5df0afe967ae827b9

## Design

The isolated fuzz_pdu target uses the existing libFuzzer/ASan/UBSan
infrastructure. Its six-byte control prefix selects framing metadata,
unit and transaction identifiers, model outcome, absent callbacks, and
response-storage policy. The remaining zero to 254 bytes are the input
PDU. The oracle uses its own rule table, byte decoding and address-range
arithmetic. Expected status, exception, response size and bytes, and
callback behavior are computed independently of production plan fields.

The rule table follows the supported FC03, FC04, FC06 and FC16 subset of
Modbus Application Protocol Specification V1.1b3 sections 6.3, 6.4, 6.6,
6.12 and 7. Invalid function-byte and metadata precedence, broadcast
handling and reservation behavior also follow project-specific contracts.
This is not a general Modbus conformance oracle.

Checks include exact status and plan requirements, metadata on valid
requests, callback counts and register contents, absence of model commits
on rejected requests or failed writes, response bytes, broadcast silence,
pre-cleared read storage, immutable input, exact-size host output allocation
and preservation of bytes beyond the reservation. Host-only malloc is not
a change to the allocation-free production library.

The deterministic seed generator combines 13 PDU shapes, six metadata
choices, six model choices and four storage policies (1872 files).
The workflow runs four feature configurations: all four functions enabled,
read-only, write-only and all four disabled. Each replays every initial
seed, then requests 200000 executions, seed 12345, max_len 260, timeout
5 seconds, and RSS limit 1024 MB. Original seeds remain separate from
the working corpus. The default local runner budget is 100000 if omitted.

## Remote verification — 2026-12-04

[Fuzzing Run 3](https://github.com/sajjadiam/embmodbus/actions/runs/47345652655)
passed all seven jobs (three CRC and four PDU). All four PDU logs were
checked individually for 1872 seed file executions, 200000 executed units,
FUZZ_PDU_PASS and successful artifact upload.

| Features | Job ID | Executions | Seed replays | cov | ft | Final corpus | Peak RSS MB | Artifact ID |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| full | 145084522387 | 200000 | 1872 | 201 | 266 | 59 | 86 | 15847587399 |
| read | 145084521893 | 200000 | 1872 | 155 | 204 | 48 | 82 | 15845803794 |
| write | 145084522204 | 200000 | 1872 | 169 | 194 | 40 | 86 | 15847811078 |
| none | 145084522075 | 200000 | 1872 | 82 | 89 | 22 | 80 | 15847781218 |

Total: 800000 campaign executions plus 7488 initial seed file replays.
No crashes, oracle mismatches, invariant violations or sanitizer errors
were reported. Executed units are not necessarily unique or accepted
inputs. cov/ft include harness and oracle instrumentation and are not
production line/branch coverage percentages. RSS is host process usage,
not target MCU RAM.

[Production Analysis Run 10](https://github.com/sajjadiam/embmodbus/actions/runs/47345652676)
passed 6/6 jobs; [Host Verification Run 12](https://github.com/sajjadiam/embmodbus/actions/runs/47345652836)
passed 21/21 jobs. Regression and CRC job conclusions were checked; their
individual logs were not re-read. Total: 34/34 successful CI jobs.

## Reproduction

    bash tests/run_fuzz_pdu.sh full  /tmp/pdu-full  200000
    bash tests/run_fuzz_pdu.sh read  /tmp/pdu-read  200000
    bash tests/run_fuzz_pdu.sh write /tmp/pdu-write 200000
    bash tests/run_fuzz_pdu.sh none  /tmp/pdu-none  200000

Use new output directories. For direct replay, rebuild fuzz_pdu with the
same feature settings and pass a retained input file to the executable.

References:
- https://www.modbus.org/modbus-specifications
- https://llvm.org/docs/LibFuzzer.html

## Limitations and closure

Finite campaigns are not proofs of correctness. The independent oracle
can share interpretation errors with the production implementation.
Only four of sixteen FC enablement combinations are fuzzed; the PDU
campaigns use the default CRC backend (CRC is not exercised by this
harness). Real transport admission, frame validation, timing, stream
fragmentation, write replay across sessions and physical hardware are
outside this PDU-only scope. Artifact upload success was observed in the
logs; archive contents were not independently downloaded and inspected.
Retention is 14 days. The production library and headers are unchanged.

Phase 7C.2 is accepted within the stated scope. Next: Phase 7C.3 RTU
framing and ordered event sequence fuzzing, including independently
computed CRC, synchronization, frame boundaries and resynchronization.
