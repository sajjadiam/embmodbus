# Phase 7E.1 — Linked flash and section accounting

Verified commit: e41703c0b7ba625b37629f8ca091b5191deb27be.
[Footprint Run 1](https://github.com/sajjadiam/embmodbus/actions/runs/47502254965):
3/3 measurement jobs, 21 linked images, 15 accounting unit-test
invocations and all 55 existing regression jobs passed.

| Configuration | AVR flash | M0+ flash | M4 flash | AVR initialized RAM |
| --- | ---: | ---: | ---: | ---: |
| baseline | 262 | 2 | 2 | 0 |
| bit | 5246 | 3204 | 2952 | 8 |
| nibble | 5314 | 3236 | 2992 | 40 |
| byte | 5750 | 3704 | 3460 | 520 |
| rtu | 3946 | 2580 | 2312 | 8 |
| mbap | 3486 | 2088 | 2160 | 0 |
| bit-port | 7546 | 4460 | 4140 | 8 |

Bytes, -Os, section GC, no LTO. Payload and span matched in each
image. ARM initialized RAM and all uninitialized RAM were zero.
CRC tables of 32/512 bytes reside in AVR SRAM with flash initialization
images; ARM tables reside in flash. AVR uses avr-libc startup; ARM
uses a synthetic link-only map without board startup. These are
controlled linked image costs, not final board firmware sizes.
Caller context, buffers, stack, IRQ and HAL costs excluded.
Artifact uploads confirmed; archives not independently inspected.

AVR GCC 7.3.0; ARM GCC 13.2.1. All three job logs inspected.
No production change. AVR flash-table relocation would need explicit
address-space access, including near/far addressing review, and is
deferred rather than added speculatively for STM32G0.

References: GNU ld/objdump documentation, AVR-Libc pgmspace documentation.
