# USB CDC ACM MBAP binding contract (Phase 6E)

This document specifies an integration contract, not a delivered USB driver.
It refines the existing Phase 0/1 transport, memory and session rules without
changing the public core API or architecture.

## Physical integration status — 2026-12-07

The consuming STM32G0B1 firmware uses its existing TEST_USB target with the pinned MBAP-only core. See the [USB HIL report](../../docs/stm32g0-usb-mbap-hil-2026-12-07.md) for functional, two 10,043-transaction endurance runs, 1,026-transaction pipeline, fault recovery and physical reconnect including WAIT_ACK claim retirement. These are isolated bench results; the production peer-side fresh-stream guarantee, physical suspend/resume and partial-parser disconnect, simultaneous instances and resource/timing qualification remain open. The contract below remains the acceptance baseline, not a claim that every gate passed.

## Scope and framing

A USB CDC ACM interface transports an ordered MBAP byte stream. This is a
project-specific binding, not native Modbus TCP, RTU over USB, or a USB class
protocol standardized by the Modbus Organization. The host needs a compatible
application. Use one EMBMODBUS_MBAP instance per independent stream/session,
enable EMBMODBUS_CFG_ENABLE_MBAP, and supply caller-owned storage and transport
callbacks; TCP support and sockets are not required.

Use the existing MBAP validation and response semantics: protocol ID zero,
length 2..254, at most 260 bytes per ADU, transaction and unit identity echoed,
no RTU CRC or inter-frame silence. Unit zero is not broadcast. USB packet,
transfer, short-packet and zero-length-packet boundaries do not delimit ADUs.
The binding must handle arbitrary fragmentation and coalescing. A USB transfer
completion is not proof of host application receipt or write success.

## Ownership and normal service

- Keep a distinct core RX assembly buffer of at least 260 bytes and an
  independent TX response slot of at least 260 bytes for the full supported ADU
  range. Endpoint buffers and any staging/ring storage are additional,
  stack-specific resources; do not infer a 520-byte total RAM footprint.
- Maintain one serialized owner for core calls and model callbacks. ISR/stack
  notifications publish bounded events or data references, with synchronization,
  cache maintenance and DMA visibility appropriate to the target. No core
  reentry. A pointer published by a callback must remain valid until the
  owner consumes it, or be copied before its original lifetime ends.
- Feed only contiguous ordered bytes belonging to the active session. Advance
  the upstream cursor by feed.consumed, retain every unconsumed suffix on
  OK/WAIT, and never rearm/reuse a referenced OUT buffer prematurely.
  Limit staging and service work; stop reading/rearming OUT when capacity
  is exhausted where the stack permits. Account for already accepted packets
  and hidden FIFOs. A lost byte or event overflow invalidates the stream;
  fail closed rather than scanning for another plausible MBAP header.
- Reserve a full response slot before application admission. WAIT leaves no
  reservation or side effects. Publish consumes the reservation on every
  result, never returns WAIT, and does not imply physical delivery. Abort
  releases only an unpublished reservation.
- For a zero-copy IN submission, keep the borrowed payload immutable until
  completion or confirmed cancellation releases every reference. For a
  copying stack, the original slot may be released only after all referenced
  bytes have been copied to independently owned storage; copied old bytes
  still require session fencing. Track partial acceptance by offset, never
  restart a committed response from byte zero after an ambiguous failure.
- Use bounded owner service steps, for example one staged RX prefix and one
  core service call per pass, plus one bounded TX progress step. Call service
  even without new input to check partial MBAP assembly deadlines. Preserve
  order and do not let an inactive interface starve other instances. Use a
  monotonic modulo-2^32 microsecond owner clock as required by the core.
  Separately bound upstream buffering, TX stall and recovery by application
  policy. USB bulk transport provides no fixed response latency.

## Session lifecycle and recovery barrier

Conceptual states: CLOSED -> ACTIVE -> FENCING -> QUIESCENT -> ACTIVE.
These are adapter policy, not new public core states or function names.

1. On reset, deconfiguration, disconnect, unrecoverable endpoint error, RX
   overflow, MBAP header error or assembly timeout, latch FENCING. Stop
   admission of new requests and block further normal core feed/service.
   Gate publication and IN submission against session loss. Define the
   admission linearization point relative to asynchronous loss events using
   the owner and stack synchronization contract. An already admitted
   application action can finish; never assume rollback or exactly-once
   delivery across retries.
2. Stop old OUT reception and IN submission, cancel or complete outstanding
   transfers, and discard unsubmitted responses and staged input. Never
   reclaim a DMA/stack-owned buffer merely because a cancellation request,
   disconnect notification or bus reset was observed.
3. Establish local quiescence: all old references are released, old queued
   data in application/stack/controller buffers cannot reach the new
   stream, and old producers/callbacks are drained or logically fenced.
   Continue bounded transport-only progress while waiting; no model
   callbacks. Unconfirmed cancellation leaves storage quarantined.
4. Establish a peer-side stream boundary as well. Host software must stop
   old producers, cancel/drain old I/O, discard stale RX and TX queues,
   and agree that the next byte begins a new ADU. An application-controlled
   out-of-band restart procedure or a verified teardown and fresh-open
   procedure may establish this boundary. The exact mechanism is selected
   with the real stack and host integration. Do not treat mount, DTR/RTS,
   line-coding changes, suspend/resume, elapsed silence or an arbitrary
   packet boundary as sufficient proof. If the boundary cannot be proved,
   stay fenced. Do not insert a new reset marker into raw MBAP data.
5. Only after both fences are satisfied, call embmodbus_reset() and begin
   the new logical session at the verified ADU boundary. Reset preserves
   core configuration and diagnostic counters. If using a fresh core init
   instead, follow its inactive-storage contract. Do not clear application
   registers or repeat writes. Re-enable producers in an order that cannot
   race with the boundary. Initial activation requires the same clean-start
   premise as reopening.

A session generation can reject stale software notifications but cannot label
untagged bytes still buffered on the host. Capture the generation and unique
transfer identity at submission (not when a delayed callback executes).
An old completion cannot release a newer transfer, even on the same endpoint.
Prevent generation/token reuse while old references or notifications can exist;
if the stack supplies no identity, use verified cancellation/drain and strict
serialization instead. Epoch counters alone do not prove safety.

Suspend/resume without loss of ordered data may preserve the session subject
to timeout policy; if integrity cannot be established, fence it. The selected
USB stack must document its actual reset, cancel, FIFO flush and completion
semantics. A generic class notification is not necessarily a release proof.

## Integration acceptance gate

Before claiming hardware support, demonstrate fragmentation/coalescing,
zero/short packets, maximum ADUs, bounded backpressure, endpoint ownership,
reset during partial RX/queued TX/in-flight TX, cancellation completion,
late events, re-enumeration, host-side stale data fencing, repeated transaction
IDs, and independent progress of other instances using the real host, stack
and target. Measure scheduling/latency and memory rather than inferring them
from the model. Include target-specific IRQ/DMA/cache behavior and ensure
access to the register model is authorized by the application.

The host contract model in tests/test_usb_binding.c exercises the existing
MBAP core and representative logical fences. It is not a USB adapter and
does not establish the real stack or peer fence; these are simulated inputs.
It has no new production hooks or API.

## References

- Modbus Organization, [official specifications](https://www.modbus.org/modbus-specifications),
  especially Application Protocol V1.1b3 and Messaging on TCP/IP Implementation Guide V1.0b.
- USB-IF, [CDC class definitions 1.2 and PSTN subclass specification](https://www.usb.org/documents?search=CDC)
  and [USB 2.0 specification library](https://www.usb.org/documents?search=usb+2.0).
- TinyUSB, [USB concepts](https://docs.tinyusb.org/en/latest/reference/usb_concepts.html)
  and [CDC serial class reference](https://docs.tinyusb.org/en/latest/reference/class/cdc.html),
  consulted as illustrative stack documentation, not a selected dependency.
