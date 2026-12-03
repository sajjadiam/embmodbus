# Phase 7B — Static analysis and coverage (verified baseline)

Baseline: 68d0f28fb0bca889b19df36ef5fdf5e1b984aceb.

## Design

Use fresh temporary CMake builds with all four function codes, diagnostics,
both framers and both optional reference adapters enabled. Measure the three
CRC backends separately. All eight existing CTest executables are required;
TCP fault injection must be supported. Coverage instrumentation is Debug/O0
without sanitizer instrumentation; the independent existing sanitizer matrix
remains required. Never merge GCC arc percentages with LLVM source-level
branch percentages or merge denominators across mutually exclusive builds.

GCC gcov JSON supplies executable line and conditional arc counts, uncovered
line locations and untaken arcs. Clang source-based coverage combines raw
profiles across test executables and deduplicates common production source
maps through llvm-cov export. Both reports include only the seven named
production C translation units, excluding tests and inline headers. Each
uses integer covered/total counts and weighted totals. An absent TU,
missing profile or incomplete measurement fails the script rather than
silently improving coverage. The proposed 95% line / 90% branch targets are
reported but are not yet CI gates, pending baseline review and gap closure.

Replay the exact production compile database with coverage flags removed,
using GCC -fanalyzer or Clang --analyze in each backend configuration.
Fail on diagnostics as well as nonzero return: Clang can report an analyzer
warning with zero exit even with -Werror. No suppressions. Analyzer success
is not a proof of absence of defects; disabled-feature path analysis,
cross-TU analysis, inline-header coverage, MC/DC and hardware validation
are outside this baseline.

## Initial tooling verification

Locally GCC 14.2 and Clang 17 exercised the script on a synthetic seven-TU,
eight-executable CMake project. Both returned the expected 7/7 covered
lines and 7/14 covered branches and zero analyzer findings. An independent
null-dereference probe confirmed Clang analyzer warning with exit zero
and GCC analyzer error with nonzero exit. These are tooling smoke tests,
not embmodbus production results. The actual source tree is not available
locally in this resumed environment; direct GitHub DNS is unavailable.
The exact smoke-tested script blob is
a8141065269d6d49bf035b563b072d83b35fd05d.

The candidate branch was used for actual remote production measurement
and regression before fast-forwarding main. No API, header or runtime C
changes. Phase 7B remains open for coverage-gap closure.

## Reproduce

    python3 tests/run_analysis.py gcc 0
    python3 tests/run_analysis.py clang 0

Repeat with 1 (nibble) and 2 (byte). Requires Linux, Python 3.10+,
CMake/CTest, the matching GCC/gcov or Clang/llvm-profdata/llvm-cov tools
and a GNU-compatible socket-wrapping linker.

References:
- https://gcc.gnu.org/onlinedocs/gcc/Invoking-Gcov.html
- https://gcc.gnu.org/onlinedocs/gcc/Static-Analyzer-Options.html
- https://clang.llvm.org/docs/analyzer/user-docs/CommandLineUsage.html
- https://clang.llvm.org/docs/SourceBasedCodeCoverage.html
- https://llvm.org/docs/CommandGuide/llvm-cov.html

## Remote measured baseline — 2026-12-03

The exact candidate 7382ba040e40031fa92ce20fd8db00daef3eb3b9 passed:
- Production analysis [Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47161840247): all six jobs successful. Each job log independently checked for 8/8 CTest passes and seven analyzed production TUs with zero reported findings/errors.
- Host verification [Run 3](https://github.com/sajjadiam/embmodbus/actions/runs/47161840629): all 21 jobs successful (20 matrix cells and Doxygen). Job conclusions checked; not all individual regression logs re-read.

| Compiler | CRC | Lines | Branches | Analysis job ID |
| --- | --- | ---: | ---: | --- |
| GCC | bitwise | 627/687 (91.27%) | 447/571 (78.28%) | 144451175524 |
| GCC | nibble | 626/686 (91.25%) | 443/567 (78.13%) | 144451175500 |
| GCC | byte | 625/685 (91.24%) | 443/567 (78.13%) | 144451175125 |
| Clang | bitwise | 820/933 (87.89%) | 460/584 (78.77%) | 144451174659 |
| Clang | nibble | 816/929 (87.84%) | 456/580 (78.62%) | 144451175020 |
| Clang | byte | 817/930 (87.85%) | 456/580 (78.62%) | 144451175685 |

The six configurations ran 48 instrumented functional CTest executions and
42 per-TU analyzer invocations. These are counts of invocations, not unique
test cases or unique translation units. No analyzer findings were reported.
The 95% line / 90% branch target is NOT MET in every configuration. The
workflow succeeds because this first measurement is informational, not a
coverage threshold gate. No production code coverage claim beyond these
full-feature Debug/O0 builds is made.

### Bitwise file breakdown

| Production file | GCC lines | GCC branches | LLVM lines | LLVM branches |
| --- | ---: | ---: | ---: | ---: |
| src/embmodbus_crc.c | 7/7 | 6/6 | 11/11 | 6/6 |
| src/embmodbus_pdu.c | 102/106 | 113/131 | 138/154 | 120/138 |
| src/embmodbus_rtu.c | 68/68 | 37/38 | 85/85 | 39/40 |
| src/embmodbus_mbap.c | 57/57 | 28/28 | 72/72 | 30/30 |
| src/embmodbus_server.c | 149/170 | 93/124 | 212/249 | 93/124 |
| ports/rtu/embmodbus_rtu_port.c | 153/176 | 104/154 | 190/229 | 104/154 |
| ports/posix/embmodbus_tcp_port.c | 91/103 | 66/90 | 112/133 | 68/92 |

### Gap review and test priorities

GCC bitwise has 124 unexecuted arcs; server (31), RTU adapter (50) and TCP
adapter (24) account for 105 (84.7%). Review of the exact source at the
candidate commit distinguishes the following categories:

1. Public argument validation: null pointers, invalid config, RX/TX
   capacity, unit and timeout boundaries, missing transport callbacks,
   wrong-mode RTU event, invalid event/token and zero service budget.
   Add table-driven negative tests respecting initialized-storage contracts.
2. Legitimate protocol and model failures: invalid request function range
   on actual CRC-valid RTU and MBAP ADUs, missing model read/write callback,
   FC16 length/byte-count disagreement and checked register-view boundaries.
   Verify exact status/exception, no unexpected application side effects
   and diagnostics where applicable.
3. Transport failure: TCP attach failure at F_GETFL/F_SETFL/SO_LINGER,
   caller fd ownership on failure; RTU overflow between processing stages,
   board fault and recovery. Use controlled events or syscall wrapping,
   not mutation of private state.
4. Defensive invariant paths: failed core execution after a valid plan
   and sufficient reservation, adapter publish/abort with impossible
   reservation identity, invalid private mode or scheduler state. Do not
   fabricate corrupted contexts just to satisfy coverage. Classify any
   residual unreachable paths against their contracts, and report them
   without silently removing them from the baseline denominator.
5. Linux EAGAIN/EWOULDBLOCK may alias; evaluate compiler-reported short
   circuit arcs separately from independent operational failure modes.

Next: add reachable negative and recovery-path tests, rerun the six coverage
cells and existing regression; compare integer counts against this baseline.
Review residual defensive arcs and target feasibility before enabling a
non-regression/threshold gate. No coverage exclusions have been applied.
This report records actual CI summaries, not a recreated full job log;
the linked runs/jobs are the original evidence.
