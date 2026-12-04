# Phase 7C.1 — Fuzzing infrastructure and CRC campaign

Baseline: e64c0f9ac736cce8600d082f7c71d57ed58dceba
Tested candidate: 7b64ca0b9352a730b238f95d00d3cf65a2811d88

## Design

Opt-in EMBMODBUS_BUILD_FUZZERS (default OFF) builds a separate static
archive from the existing production source list and configuration
definitions. Normal library and adapter targets remain unchanged.
The initial target requires native Linux Clang with libFuzzer and RTU
enabled. Only the separate archive and harness receive fuzz instrumentation,
ASan, UBSan, O1, debug information and fatal sanitizer diagnostics.

The CRC harness interprets two big-endian seed bytes followed by up to
256 payload bytes. Out-of-contract input lengths are ignored. It compares
the selected production CRC with an independent MSB-first polynomial
reference using bit reversal and polynomial 0x8005, checks empty-input
identity, three incremental splits (zero, data-dependent, end), and the
zero residue after appending the CRC low byte first. Checks use abort(),
not assert(), so optimized builds cannot disable them.

The deterministic generator creates 12 seed files. Each campaign first
replays these seeds as files, then mutates a separate working corpus.
The runner creates a new output directory, uses a temporary build, saves
compile commands and logs, and checks for unexpected failure artifacts.
It requests 100000 runs with seed 12345, max_len 258, timeout 5 seconds,
RSS limit 1024 MB and fatal ASan/UBSan settings. The workflow retains
the campaign directory via a SHA-pinned upload-artifact action for 14 days.

## Remote verification — 2026-12-04

[CRC Fuzzing Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47335880530)
completed all three jobs. Individual logs verified 12 seed replays,
100000 executed units, FUZZ_CRC_PASS, and successful job conclusions.

| Backend | Job ID | Executed units | cov | ft | Final corpus | Peak RSS MB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| bitwise | 145050991406 | 100000 | 17 | 59 | 27 | 48 |
| nibble | 145050991838 | 100000 | 16 | 53 | 24 | 47 |
| byte | 145050991883 | 100000 | 16 | 53 | 24 | 47 |

Total: 300000 campaign executions plus 36 initial seed file replays.
No crashes, invariant failures or sanitizer errors were reported.
The campaign execution count is not a count of unique inputs or of
inputs accepted by the harness. cov and ft are libFuzzer counters,
not percentages. RSS includes the host runtime and sanitizers.

[Production Analysis Run 8](https://github.com/sajjadiam/embmodbus/actions/runs/47335880485)
passed all six jobs.
[Host Verification Run 10](https://github.com/sajjadiam/embmodbus/actions/runs/47335880322)
passed all 21 jobs. For these two regression workflows the job conclusions
were checked, not every individual log.

## Reproduction

    bash tests/run_fuzz_crc.sh 0 /tmp/embmodbus-fuzz-bit 100000
    bash tests/run_fuzz_crc.sh 1 /tmp/embmodbus-fuzz-nibble 100000
    bash tests/run_fuzz_crc.sh 2 /tmp/embmodbus-fuzz-byte 100000

Output directories must not already exist. For a retained input, rebuild
the same candidate and backend with the same compiler, using
EMBMODBUS_BUILD_FUZZERS=ON and the fuzz_crc target, and invoke fuzz_crc
with the input file as its argument.

References: https://llvm.org/docs/LibFuzzer.html
and the existing CRC contract and golden vectors.

## Limitations and next work

Native GitHub Actions execution was used because direct local GitHub DNS
was unavailable. The fixed seed and input budget support reproduction,
but exact corpus order and execution traces across compiler/runtime
versions are not guaranteed. The CRC reference is independent of the
production implementation, not a separately certified implementation.
Finite campaigns do not prove CRC correctness for all inputs. Artifact
retention is limited to 14 days; long-term crash replay policy remains
part of Phase 7C.6. Workflow job success was checked, but uploaded
artifact contents were not independently downloaded and inspected.

No production C or public header changes. Phase 7C.1 is accepted in
its initial infrastructure and CRC scope. Next: Phase 7C.2 PDU
validation/execution with independent behavioral checks. RTU, MBAP,
lifecycle fuzzing and final replay/CI acceptance remain open.
