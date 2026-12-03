# Phase 6F — Final verification

Baseline: 3e5d740f7c7eafcecf63be79b69a49e4f7135d38.

## Scope and changes

All 24 baseline build/source/header/test files matched Git blob hashes. Review
the Phase 0/1 contract, Phase 6A–6E reports, current server/framer and adapter
contracts and test coverage. No new runtime architecture or API is necessary.

A Release build of the baseline with GCC failed with warnings treated as
errors: test_mbap.c did not undefine NDEBUG before including assert.h.
Several assertions execute test operations, so disabling them also removes
test activity. C11 7.2.1.1 specifies the NDEBUG behavior of assert. Apply
the same test-only guard used by the other assertion-based test executables.
Production Release flags are unchanged. Clarify the TCP service Doxygen
contract: at most one 64-byte recv OR one 64-byte send, plus at most one
core service; staged input may be consumed without a socket call.

Tested blobs:
- tests/test_mbap.c: 4d2369aecb677f4fdab29ae79b73061d474019ae
- ports/posix/embmodbus_tcp_port.h: 527a46f2450790338d10228740626b186a2b9e71

## Requirements traceability

| Phase 6 requirement | Evidence | Scope |
| --- | --- | --- |
| Simultaneous RTU/TCP and multiple instances | test_mixed; Phase 6B | Two simulated RTU links and two real loopback TCP connections |
| Independent state and shared register model | test_mixed; test_rtu; test_tcp_fault | Serialized owner, distinct transport storage, coherent model callbacks |
| Arbitration and independent progress under backpressure | test_mixed | Application round-robin, not a general fairness proof |
| RX overflow recovery | test_rtu_port: test_overflow | Ordered event queue overflow and resynchronization |
| Reserve WAIT and reserve failure | test_rtu: test_admission, test_other_functions; test_mbap: flow | No new unicast side effects before admission |
| Publish failure and internal write replay prevention | test_rtu, test_mbap, test_tcp_fault, test_usb_binding | One admitted request; no remote exactly-once guarantee |
| Reset during partial RX, queued TX and in-flight TX | test_tcp, test_tcp_fault, test_rtu_port, test_usb_binding | TCP real or scripted, RTU/USB ownership model |
| Stale RX/TX and response fencing | Phase 6A, 6D, 6E tests | Caller fences external events; USB stack and peer fences simulated |
| Connection loss, short I/O, EAGAIN/EINTR | test_tcp_fault; test_tcp | Scripted results plus real loopback |
| Independent instance failure | test_tcp_fault: session_reuse; test_mixed | Other connection retains RX/TX and can progress |
| TX ownership integrity | test_rtu_port, test_mixed, test_tcp_fault, test_usb_binding | Checked retention and immutability in tested paths |
| Bounded service | test_mixed, test_tcp_fault; source audit | Bounded calls/bytes/tokens; no hardware WCET claim |
| USB MBAP contract | ports/usb/README.md; test_usb_binding | Contract and host model only |
| Regression | matrix and supplementary logs | Host compiler/configuration coverage |

These are scenario and configuration checks, not measured line/branch/MC/DC
coverage. Phase 7 owns coverage instrumentation, fuzzing and deeper static
analysis.

## Verification

GCC 14.2 and Clang 17; existing strict C11 warnings as errors. All original
16 sanitizer configurations completed in four batches (same flags as
tests/run_matrix.sh, builds with --parallel 4). 116 CTest invocations,
112 functional runs and four disabled-framer stubs. No ASan/UBSan errors
reported. See phase-6f-matrix.log.

Four supplementary builds: GCC and Clang Release with both adapters
enabled (8/8 each, no sanitizer); GCC and Clang with ASan/UBSan, MBAP on,
RTU and TCP off (4/4 each, including one RTU stub each). The latter builds
contain neither reference adapter archive; the USB binding model still
runs. Total successful configurations: 20; CTest invocations: 140,
including six disabled-mode stubs; functional invocations: 134.
Baseline Release failure is excluded.

Each of the seven headers compiled standalone using GCC and Clang under
default, RTU-only and MBAP-only feature selections (42 checks). Clang
also used -Wdocumentation -Wdocumentation-pedantic with -Werror.
Header probes include a dummy typedef to avoid an empty translation
unit when a feature header is disabled. This checks compiler-recognized
documentation diagnostics, not complete Doxygen documentation coverage.
All seven have file-level Doxygen; some individual fields/enumerators
still lack descriptions. Doxygen was not installed; package-repository
DNS was unavailable. No generator output, warning-free Doxygen build or
member completeness claim. See phase-6f-extra.log.

GNU nm inspection of default Release production archives from both
compilers found no defined writable-data symbols and no direct imports
of malloc, calloc, realloc, free or aligned_alloc. This is a scoped
symbol check, not a claim about all external callbacks or OS internals.

Reproduce supplementary Release builds with:
    cmake -S . -B /tmp/embmodbus-release -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release -DEMBMODBUS_BUILD_RTU_PORT=ON -DEMBMODBUS_BUILD_TCP_PORT=ON
    cmake --build /tmp/embmodbus-release --parallel 4
    ctest --test-dir /tmp/embmodbus-release --output-on-failure
For MBAP without TCP/RTU, use a fresh build directory, remove
CMAKE_BUILD_TYPE=Release and add -DEMBMODBUS_SANITIZE=ON
-DEMBMODBUS_ENABLE_RTU=OFF -DEMBMODBUS_ENABLE_TCP=OFF. Repeat with clang.

References: existing Phase 0/1 contracts, Modbus Organization specifications
(https://www.modbus.org/modbus-specifications), C11 assert semantics
(https://en.cppreference.com/w/c/error/assert), Doxygen warning settings
(https://www.doxygen.nl/manual/config.html). No new normative standards
PDF review is claimed.

## Closure and remaining work

Phase 6 host scope is complete; no claim of release readiness. The real
USB binding/peer restart procedure, physical RS485/STM32 hardware Phase 4B,
concurrent-thread validation and measured real-time bounds remain open.
The deterministic socket test requires a GNU-compatible linker; compiler
ID alone does not establish linker support on every platform. Phase 7
should add a linker capability check, repeatable Doxygen generation and
member-level documentation audit, CI, measured coverage and coverage-guided
fuzzing, static analysis, cross-architecture/resource/CRC measurements,
independent-client interoperability, hardware checks where possible and
release gates. License remains undecided. Client implementation remains
a later milestone requiring architecture/API approval.
