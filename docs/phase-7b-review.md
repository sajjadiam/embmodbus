# Phase 7B — Static analysis and coverage (baseline candidate)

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

The candidate branch is for actual remote production measurement and
regression before any fast-forward of main. No API, header or runtime C
changes. Phase 7B remains open; results and coverage gaps must be reviewed.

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
