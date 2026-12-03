# Phase 7A — CI, build system and Doxygen

Baseline: d646b8819285f9a75f3202c68c64c02ea818a0bb.

## Design

The shared tests/run_matrix.sh entry point runs all 20 compiler/configuration
cells or one selected cell for GitHub Actions. Debug configurations use
ASan/UBSan with fatal sanitizer errors; Release is optimized and unsanitized.
The usb-only cell enables MBAP without RTU/TCP. The script uses temporary
build directories with cleanup and bounded CTest execution. The workflow
runs on push, pull request and manual dispatch, with read-only contents
permission, checkout pinned to v4.2.2 SHA and ubuntu-24.04 runner. Runner
image updates and package versions are not fully pinned: configuration
reproducibility, not bit-for-bit reproducibility.

The TCP fault test now probes actual compile/link support for
--wrap=send and --wrap=recv using CheckCSourceCompiles rather than compiler
identity. Ordinary unsupported linkers can skip the test; the CI matrix
requires it when the TCP adapter is built. No production C source changes.

Doxygen documentation extends seven headers, including struct and enum
members and the configuration helper macro. The Doxyfile selects the
full-feature header reference, including private interfaces, excludes
include guards, and enables warnings for missing members, enum values
and parameter documentation. The independent documentation job installs
Doxygen and runs tests/check_docs.sh, which generates outside the source
tree, fails on warnings and checks for HTML output. No generated HTML is
committed.

## Verification status

The preceding Phase 7A local execution reported 20/20 configurations,
140 CTest invocations including six disabled-mode stubs (134 functional
invocations), 16 successful linker probes, no reported sanitizer errors,
42/42 standalone header compilation checks, and successful simulated
unsupported-linker skip and required-test failure checks. It also reported
125 newly documented struct/enum members and comment-only header changes.

The original raw local Matrix log is not available in the resumed working
environment and was not uploaded to GitHub. These figures are retained
as prior reported results, not a fresh execution or a recovered raw log.
The 13 implementation blobs were recovered directly from GitHub by SHA
and are the exact candidates from that local review. Doxygen was unavailable
locally; compiler documentation checks are not a substitute for generation.
## Remote acceptance — verified 2026-12-03

The exact implementation commit a3590c7537655eb21238a0563e8e30105ed76148
passed [GitHub Actions Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47156762871).
The workflow concluded success; all 21 individual jobs completed successfully
(20 host compiler/configuration cells and one documentation job). The actual
logs of gcc/bit and clang/release showed successful socket-wrap probes and
8/8 CTest passes in each sampled cell. The documentation job 144432803488
installed Doxygen 1.9.8+ds-2ubuntu0.1 and printed `Doxygen header reference PASS`.
The script requires warning-free generation and nonempty html/index.html.
These are independently verified remote results, not a reconstruction of
missing local logs.

## Reproduction

    bash tests/run_matrix.sh
    bash tests/run_matrix.sh gcc bit
    bash tests/run_matrix.sh clang release
    bash tests/check_docs.sh

References:
- https://cmake.org/cmake/help/latest/module/CheckCSourceCompiles.html
- https://sourceware.org/binutils/docs/ld/Options.html
- https://www.doxygen.nl/manual/config.html

Phase 7A is closed within the approved CI/documentation scope. Subsequent coverage, static analysis, fuzzing, cross-target
measurements, interoperability, physical hardware and release gates are
outside this commit.
