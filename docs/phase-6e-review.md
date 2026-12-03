# Phase 6E — USB MBAP integration contract

Baseline: 1fd5a4d97441bfdf7f73d820922f30b5084d7a9e.

## Scope and decision

The Phase 0/1 contracts already require an explicit USB stream reset and
old-session fencing. No new production code, public API, layout, or protocol
architecture is needed to specify the binding. Document the stack-independent
requirements in ports/usb/README.md and link them from the TCP port guidance.
A physical CDC driver and host restart mechanism are not delivered.

The USB-IF CDC specification index and TinyUSB USB concepts documentation were
consulted. The latter covers bulk transport, endpoint ownership concepts,
flow control and device state transitions. These sources motivate the
integration constraints; no complete normative USB PDF review or USB
conformance claim is made. The project-specific recovery procedure is not a
standardized USB or Modbus handshake.

## Verification

All 23 baseline build/test files matched Git blob hashes. Final tested blobs:

- CMakeLists.txt: dd21dd77694808c32b50a9b08c5a3eb048da992c
- tests/test_usb_binding.c: 0f10c61e6985cbc039d49841d0674647a335c94a

The new host contract model links the actual core and is registered only
when MBAP is enabled, independently of native TCP. It covers every split
position of a 12-byte FC06 ADU with an empty feed, coalesced requests and
retained suffix, WAIT while TX is owned, reset of a pending second request
while a prior response is in flight, rejection of old-generation input
and completion, reopen gated by simulated stack/peer fences, partial RX
and queued TX reset, malformed MBAP header, assembly timeout across clock
wrap and publish failure after application admission. Disabled FC06 builds
check exception bytes and zero writes. TX immutability is checked at the
simulated completion.

GCC 14.2 and Clang 17, strict C11 and ASan/UBSan. All 16 configurations
passed, run in four batches with the existing matrix options and parallel
builds. The focused default configuration passed eight CTest tests. Matrix
totals: 116 CTest invocations including four disabled-mode stubs; 112
functional invocations, including 14 USB binding model invocations. No
sanitizer errors reported. See phase-6e-matrix.log for actual matrix output.

## Limitations

The model assumes serialized events, truthful stack-drained and peer-fenced
inputs, and one outstanding simulated IN transfer. It is not proof of USB
driver behavior, asynchronous cancellation, same-generation duplicate
completion, physical endpoint behavior, host FIFO clearing, or WCET.
The real binding must satisfy the documented per-transfer identity or
drain requirements. No USB hardware, descriptor/enumeration integration,
Doxygen generation, or formal protocol conformance validation was performed.
The USB standard does not itself guarantee application session boundaries.
No physical RS485 validation is claimed. Next: Phase 6F final verification.
