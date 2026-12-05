# Phase 7C.5 — Server lifecycle and transport ownership fuzzing

Baseline: c9004b2d5f64496420af3269c573a6c938e01eaa
Tested candidate: 6afc2717f16b0e16611fb3c972fd1a84cc6d93fc

## Design

The isolated fuzz_server target requires both framers and all four supported
function codes. Each input contains up to 128 eight-byte operation records.
Two independently initialized RTU/MBAP servers share a serialized eight-word
application model, compared after every operation against a separate reference
map. Generated CRC-correct RTU and MBAP requests cover FC03/04/06/16,
unsupported functions, zero read quantity, RTU broadcast and wrong unit,
variable read/write counts and application address/failure results.
The harness checks callback metadata, exact response ADUs, independently
constructed CRC, reserved capacity, buffer guards, callback counts and
unmodified peer RX/TX storage.

Transport choices include WAIT, SESSION_LOST, TRANSPORT_FAULT, deliberately
invalid short or null successful reservations, and failed publication.
The last two invalid reservation choices deliberately exercise defensive
contract-violation handling, not valid transport behavior. Publication consumes
the reservation even on failure; storage can remain owned until explicit
completion or fencing. Repeated service must not replay a committed write.
Reset fences simulated transport ownership before invoking the core reset;
RTU receives a fresh GAP35. No private state mutation or production hooks.

The seed generator crosses endpoint, FC selection, unit, reserve result,
publish result and model result (1944 sequences), plus two fault-operation
seeds. The script replays 1946 initial files per backend, then runs libFuzzer
with seed 12345, max_len 1024, timeout 5 seconds, RSS limit 1024 MB,
fatal ASan/UBSan and preserved artifacts. All three builds use both framers.

## Remote verification — 2026-12-05

[Fuzzing Run 9](https://github.com/sajjadiam/embmodbus/actions/runs/47481096647)
passed 16/16 jobs. All three new server job logs were checked for seed replays,
executed units, completion marker and artifact upload.

| CRC | Job ID | Executions | Initial replays | cov | ft | Corpus | Peak RSS MB | Artifact ID |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| bitwise | 145551975674 | 200000 | 1946 | 319 | 1650 | 325 | 187 | 15916720617 |
| nibble | 145551975543 | 200000 | 1946 | 318 | 1663 | 328 | 186 | 15916620588 |
| byte | 145551975678 | 200000 | 1946 | 318 | 1668 | 333 | 194 | 15916446063 |

Total: 600000 campaign invocations plus 5838 initial seed replays.
No crashes, oracle mismatches, sanitizer errors or retained failure inputs
were reported. Counts are invocations, not unique or accepted inputs.
cov/ft include harness/oracle instrumentation; RSS is host process usage.

[Host Verification Run 18](https://github.com/sajjadiam/embmodbus/actions/runs/47481096652)
passed all 21 jobs including Doxygen.
[Production Analysis Run 16](https://github.com/sajjadiam/embmodbus/actions/runs/47481096686)
passed all six jobs. Prior fuzz/regression job conclusions were checked,
not every individual log. Total 43/43 candidate jobs.

## Reproduction

    bash tests/run_fuzz_server.sh 0 /tmp/fuzz-server-bit 200000
    bash tests/run_fuzz_server.sh 1 /tmp/fuzz-server-nibble 200000
    bash tests/run_fuzz_server.sh 2 /tmp/fuzz-server-byte 200000

Use new directories. To replay a file, rebuild fuzz_server with the same
CRC mode and compiler and pass the file directly to the binary.

References:
- https://www.modbus.org/modbus-specifications
- https://llvm.org/docs/LibFuzzer.html
- Existing public API and transport ownership contracts.

## Scope and limitations

All 14 production C/header blobs match the baseline. This is serialized
host software verification, not thread safety, physical RS485, USB, DMA,
or formal conformance. The register model is small; maximum PDU sizes are
tested separately in earlier harnesses. The oracle shares some policy
helpers with simulated callbacks; it is not a fully independent Modbus
implementation. Corpus artifacts were uploaded but their contents were
not independently downloaded and inspected. Retention is 14 days.
Independent replay of evolved corpora remains outstanding; initial replay
is confirmed, not evolved-corpus replay. Phase 7C.5 is accepted for the
defined host campaign scope. Do not equate this with release readiness.
Next: cross-architecture verification, keeping the remaining replay and
hardware limitations visible as release gates.
