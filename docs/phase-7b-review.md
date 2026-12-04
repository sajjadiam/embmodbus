# Phase 7B — Static analysis and coverage (verified acceptance)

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
silently improving coverage. At baseline, the proposed 95% line / 90% branch targets were
informational. The final gate and the narrow LLVM mapping adjustment are
documented below.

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
changes. The baseline was followed by the coverage-gap closure and gate
acceptance recorded below.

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

These were the baseline priorities. The subsequent work and final gate
are recorded below. No coverage exclusions were applied to the baseline.
This report records actual CI summaries, not a recreated full job log;
the linked runs/jobs are the original evidence.

## Coverage gap closure — Phase 7B.2

The candidate branch added reachable negative and recovery tests to the
existing protocol, RTU, MBAP, RTU-port and TCP-fault executables. Coverage
includes public argument guards, missing application callbacks, invalid
request metadata/function bytes, malformed FC16, UART fault, overflow
before pop/before admission/at reservation, broadcast FC16, invalid
successful TX reservation, and attach failures at F_GETFL, F_SETFL and
SO_LINGER. No private core state was corrupted to inflate coverage.

The first GCC-instrumented TCP test exposed an interaction between linker
wrapping of fcntl and the gcov runtime's profile-file locks. The test
wrapper was corrected to pass the supported lock commands with their
struct flock pointer and restrict failure injection to the selected socket
descriptor. The CMake probe now links all four wrapped functions
(send, recv, fcntl, setsockopt). This was a harness defect, not an
established production Modbus defect.

Candidate 77e9e28159df9323ef183d7d527b81321e12feab passed
[analysis Run 5](https://github.com/sajjadiam/embmodbus/actions/runs/47332991344)
(6/6) and [host Run 7](https://github.com/sajjadiam/embmodbus/actions/runs/47332991444)
(21/21). The LLVM raw line threshold remained unmet. Its missed-line report
identified eight non-executable preprocessor directive lines in
function_enabled() in src/embmodbus_pdu.c. All PDU executable lines in GCC
and all PDU branches in both tools were covered.

## Coverage policy — Phase 7B.3

The LLVM source-based coverage documentation, in its Switch Statements
section (https://clang.llvm.org/docs/SourceBasedCodeCoverage.html), describes
uncovered regions between switch cases. Here the eight counted-but-uncovered
lines are precisely the four #if / #endif pairs around the enabled function
cases (source lines 20, 22, 23, 25, 26, 28, 29, 31).

Keep raw line and branch counts visible and unchanged. For the LLVM gate
only, subtract from the line denominator the verified missed directives
from that exact source fragment. No executed-line numerator increase,
branch adjustment, executable statement exclusion or defensive-path
exclusion is allowed. tests/coverage_policy.py verifies that summary and
show missed-line counts agree per file, the exact switch source fragment
appears once, its case/default lines are not missed, and PDU branch
coverage is complete. A changed fragment or missed PDU branch disables the
adjustment; inconsistent reporting raises an error. The six policy unit
tests exercise exact gap, changed source, uncovered case, uncovered branch,
report mismatch and integer threshold boundaries.

CI now enforces at least 95% line coverage (GCC raw or LLVM narrowly
adjusted) and 90% branch coverage (raw for both), in each of the six
compiler/CRC cells. These are engineering thresholds, not a standard's
requirements, nor a monotonic non-regression guarantee above the floor.
LLVM raw 95% is NOT met. The adjusted measure is not the native llvm-cov
percentage and must always be distinguished from it.

## Final remote acceptance — 2026-12-04

Exact tested candidate: e3931cf96f3348f0bb11ee73768c10d2c1dba90a.

- [Production Analysis Run 6](https://github.com/sajjadiam/embmodbus/actions/runs/47333888883):
  6/6 successful jobs. All six logs checked for 8/8 CTest passes,
  six policy unit tests, COVERAGE_GATE PASS and seven analyzer TUs
  with zero reported findings/errors.
- [Host Verification Run 8](https://github.com/sajjadiam/embmodbus/actions/runs/47333888882):
  all 21 job conclusions successful (20 compiler/configuration cells
  and one Doxygen job). Individual host logs were not all re-read.

| Compiler | CRC | Raw lines | Gate lines | Raw branches | Job ID |
| --- | --- | ---: | ---: | ---: | --- |
| GCC | bitwise | 660/687 (96.07%) | 660/687 (96.07%) | 531/571 (92.99%) | 145044196513 |
| GCC | nibble | 659/686 (96.06%) | 659/686 (96.06%) | 527/567 (92.95%) | 145044196561 |
| GCC | byte | 658/685 (96.06%) | 658/685 (96.06%) | 527/567 (92.95%) | 145044196361 |
| Clang | bitwise | 883/933 (94.64%) | 883/925 (95.46%) | 544/584 (93.15%) | 145044196052 |
| Clang | nibble | 879/929 (94.62%) | 879/921 (95.44%) | 540/580 (93.10%) | 145044196314 |
| Clang | byte | 880/930 (94.62%) | 880/922 (95.44%) | 540/580 (93.10%) | 145044196258 |

Final counts: 48 instrumented functional CTest invocations, 42 per-TU
analyzer invocations, 36 coverage-policy unit-test invocations, all
successful. These are repeated invocations across cells, not distinct
test cases. The raw GCC bitwise branch gap fell from 124 to 40 arcs.
The raw LLVM bitwise branch gap likewise fell from 124 to 40. Raw GCC
line gap is 27; raw LLVM line gap is 50 (42 after the directive-only
correction). Residual branches and executable lines remain in the
denominator.

The remaining reported gaps include defensive mode/state fallbacks,
reservation/publish/abort invariants and platform-specific short circuit
arcs such as the Linux EAGAIN/EWOULDBLOCK alias. The source contracts
constrain their normal reachability; this is not a formal proof that every
residual path is unreachable. No arbitrary private-state mutation was
used. Any later evidence of a reachable defect must be addressed.

## Closure

Phase 7B is complete in its stated full-feature host scope, using the
explicit gate metric above. All changed implementation files are confined
to tests, CMake and the analysis workflow; production .c files and
headers are unchanged. The final acceptance commit adds documentation
only to the tested candidate. Static analysis is per-TU, not cross-TU,
and zero reported findings is not a proof of absence of bugs. Inline
header coverage, MC/DC, feature-disabled analysis coverage, hardware,
real USB integration, independent interoperability, resource measurement,
formal conformance and release readiness remain outside this acceptance.

Next: Phase 7C, coverage-guided fuzzing with reproducible seeds and
sanitizers, independent behavioral invariants and corpus/crash replay.
