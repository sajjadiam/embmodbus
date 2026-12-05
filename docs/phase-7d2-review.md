# Phase 7D.2 — AVR 16-bit integer runtime verification

Baseline: e2005a516f76cc00b8606230eae0c037e2d6d6ec
Tested candidate: fe39f0c295522dcdceb497866591ea0850ef97c3

## Design

Execute the existing applicable protocol, RTU, RTU reference adapter,
MBAP and USB binding model tests as separately linked ATmega2560
firmware images. AVR-GCC 7.3.0, AVR-Libc, -Os, C11, strict warnings
and -Werror are used. Production objects are freestanding; the tests
use the normal AVR startup and libc. Static assertions require 8-bit
bytes and 16-bit int, size_t and data pointers. TCP is disabled.
The five configurations select all three CRC backends and RTU-only
or MBAP-only. No existing test source or production source is modified.

A test-only entry point renames the original test main at compilation,
redirects stdout/stderr to a discard stream, and writes a volatile
SRAM result byte. The supervisor reads the mailbox address from the
ELF symbol table, requires a running marker before accepting a success
marker, distinguishes explicit failures from stopped/crashed CPU and
cycle timeout, and uses an independent host timeout. Normal return
zero is the only success path. Linker wrappers intercept abort and
exit; six control images check success, nonzero return, abort,
exit(EXIT_FAILURE), infinite loop and failed assertion before each
configuration. Mailbox/stream/wrappers are test-only infrastructure.

The existing test_protocol malformed matrix uses heap allocation in
the test, not the library. It is not reduced for AVR. This verifies
integer promotion, arithmetic and protocol behavior on a real
16-bit-int ABI in simulation rather than simply compiling for it.

## Remote verification — 2026-12-05

[AVR Runtime Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47497267275)
passed 5/5 jobs. All five job logs were inspected for each control
result, each firmware completion and artifact upload. simavr 1.6
(package 1.6+dfsg-3build2), simulated clock 16 MHz.

| Configuration | Functional | Controls | Job ID | Artifact ID |
| --- | ---: | ---: | ---: | ---: |
| bit | 5/5 | 6/6 | 145603066637 | 15923400458 |
| nibble | 5/5 | 6/6 | 145603066666 | 15922964307 |
| byte | 5/5 | 6/6 | 145603066599 | 15922548302 |
| rtu | 3/3 | 6/6 | 145603066561 | 15922914334 |
| mbap | 3/3 | 6/6 | 145603066280 | 15922968764 |

Functional executions: 21/21. Supervisor controls: 30/30.
Expected negative-control failures and timeouts are not production
test failures. No functional assertion failure or timeout reported.

### Observed simulated cycles (entire firmware execution)

| Configuration | protocol | RTU | RTU adapter | MBAP | USB model |
| --- | ---: | ---: | ---: | ---: | ---: |
| bit | 1551528994 | 547838 | 351568 | 189320 | 164868 |
| nibble | 1500330730 | 408582 | 335408 | 189608 | 165156 |
| byte | 1443914068 | 258840 | 321152 | 193928 | 169476 |
| rtu | 1551528994 | 542186 | 346137 | n/a | n/a |
| mbap | 1013830054 | n/a | n/a | 186060 | 162727 |

The cycle counts include startup, test code, model callbacks, allocator
where applicable, and result signaling. They are not isolated CRC
benchmarks, physical timing measurements, or production WCET. All
functional executions stayed within the selected 4-billion-cycle
and 300-second host limits. Control cycle budget is 1 million.

Regression on the same candidate:
- [Host verification Run 24](https://github.com/sajjadiam/embmodbus/actions/runs/47497267176): 21/21.
- [Cross architecture Run 5](https://github.com/sajjadiam/embmodbus/actions/runs/47497267208): 7/7.
- [Production analysis Run 22](https://github.com/sajjadiam/embmodbus/actions/runs/47497267241): 6/6.
- [Fuzzing Run 15](https://github.com/sajjadiam/embmodbus/actions/runs/47497267181): 16/16.

All 55 candidate CI jobs passed. Regression job conclusions checked;
their individual logs were not re-read. All 14 production C/header
blobs match the baseline.

## Reproduction

    bash tests/run_avr_runtime.sh bit /tmp/avr-bit
    bash tests/run_avr_runtime.sh nibble /tmp/avr-nibble
    bash tests/run_avr_runtime.sh byte /tmp/avr-byte
    bash tests/run_avr_runtime.sh rtu /tmp/avr-rtu
    bash tests/run_avr_runtime.sh mbap /tmp/avr-mbap

Use fresh output directories and packages listed in the AVR workflow.
Artifacts include ELF files, maps and logs; upload confirmed, but
archive contents were not independently downloaded. Retention 14 days.

References:
- https://github.com/buserror/simavr
- https://avrdudes.github.io/avr-libc/
- https://gcc.gnu.org/onlinedocs/gcc/AVR-Options.html

## Acceptance and limitations

Phase 7D.2 is accepted for the defined simulated ATmega2560 runtime
scope. This is not a physical AVR board test, independent proof of
all 16-bit toolchains, a peripheral timing test, stack high-water
measurement or a proof of absence of memory corruption. MSP430,
PIC, Xtensa, actual UART/RS485, USB, IRQ/DMA and target hardware
remain unverified. Diagnostic text is discarded by the test wrapper;
a failure marker may require further debugging. Simulator and runner
package revisions are not fully pinned. The initial execution budgets
are engineering choices, not runtime requirements imposed on the core.
Independent replay of evolved fuzz corpora remains outstanding.

Next: Phase 7E resource accounting and isolated CRC performance
measurement, with architecture-dependent data placement and stack
accounting kept separate from physical timing claims.
