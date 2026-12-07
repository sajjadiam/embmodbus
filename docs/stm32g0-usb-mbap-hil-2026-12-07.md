# STM32G0B1 USB CDC ACM — TEST_USB MBAP hardware-in-the-loop report

Date: 2026-12-07. Status: **isolated USB MBAP functional, endurance, backpressure, selected fault/reconnect and interrupted TX ownership HIL PASS; production qualification OPEN**.

## 1. Provenance and scope

- Pinned library: [4271199](https://github.com/sajjadiam/embmodbus/commit/427119943d0ce6995e9bd6c9116f41ebb6eb9ba5), unchanged vendored core.
- Consumer: [STM32G0B1 motor controller](https://github.com/sajjadiam/stm32g0b1-motor-controller); canonical [FW-10 evidence](https://github.com/sajjadiam/stm32g0b1-motor-controller/blob/5564ff16b04f61af3fe88b4b6c543036ef0ed13e/docs/firmware/stages/FW-10-communications.md).
- Existing Keil TEST_USB target; initial binding [61117b3](https://github.com/sajjadiam/stm32g0b1-motor-controller/commit/61117b3f37753364a0fb3b97464107b4b2e3d959), fresh-class recovery [6dfdca4](https://github.com/sajjadiam/stm32g0b1-motor-controller/commit/6dfdca49b7d68cf3b8a5ac64dccac4d4b3000b6b), final firmware [b005473](https://github.com/sajjadiam/stm32g0b1-motor-controller/commit/b005473ea083123cdb925e11f6b4a9f6fe64ecc5).
- [Bench binding](https://github.com/sajjadiam/stm32g0b1-motor-controller/tree/b005473ea083123cdb925e11f6b4a9f6fe64ecc5/firmware/MotorDriver/Tests/USB), [USB Port](https://github.com/sajjadiam/stm32g0b1-motor-controller/tree/b005473ea083123cdb925e11f6b4a9f6fe64ecc5/firmware/MotorDriver/App/Communications/USB_CDC/Port), [independent Python client](https://github.com/sajjadiam/stm32g0b1-motor-controller/blob/b005473ea083123cdb925e11f6b4a9f6fe64ecc5/tests/host/USB_Port/modbus_mbap.py).
- Owner-reported actual hardware logs and debugger snapshots, not a new HIL run by this repository. Original images, USB analyzer captures, exact host driver/toolchain versions and final MAP/AXF are not archived here.
- Inert register model only. No motor commands, no simultaneous RTU/MBAP activity and no production release. The board-specific source remains in the consumer repository.

## 2. Configuration and integration

| Item | Tested configuration |
| --- | --- |
| MCU / link | STM32G0B1, USB full-speed CDC ACM |
| Stack | Existing ST CDC/HAL/PCD and consumer USB Port |
| Framing | Project-specific MBAP byte stream, no TCP/IP and no RTU CRC |
| Compile definitions | RTU=0, MBAP=1, TCP=0 (EMBMODBUS_CFG_ENABLE_*), C11 |
| RX | Existing 64-byte OUT buffer, 512-byte RX ring; 64-byte stage; separate 260-byte core assembly |
| TX | Existing 3 x 260-byte slots; response built directly into reserved slot |
| Model | 128 Holding Registers initially 0x1000+i; 128 Input Registers 0x2000+i |
| Functions | FC03/04/06/16; MBAP transaction and unit identity echoed; unit zero is unicast |
| Owner | Main: bounded Port service, core service, at most one staged feed per pass |
| Clock | HAL_GetTick()*1000, modulo 32-bit us, 1 ms resolution; assembly timeout 1 s |
| Host | Windows, pyserial COM8; 115200 CDC line coding, not USB physical baud |
| Bench selection | g_usb_bench_modbus=1 default; 0 restores raw/duplex bench at startup |
| Recovery selection | g_usb_modbus_reconnect=1 default; 0 permanent fence at startup |

The binding retains feed.consumed suffixes on OK/WAIT, never calls Port service with an outstanding producer reservation, and gates model callbacks and publication against the current generation. TX reserve WAIT is not admission. Publication is not physical delivery. Endpoint packet and ZLP boundaries are not MBAP boundaries. The maximum supported FC03/04 response and FC16 request in this suite are 259 bytes, while the general MBAP storage capacity is 260 bytes.

Historical raw USB RX evidence is separate: 32768 bytes before and after five reconnects without MCU reset, no mismatch/extra/faults, as recorded in FW-10. Do not count this as MBAP evidence or infer a separate raw TX qualification from the MBAP runs.

## 3. Functional and endurance

| Campaign | Firmware | Transactions | RX/fed bytes | Reads | Writes | TX WAIT | Result |
| --- | --- | ---: | ---: | ---: | ---: | ---: | --- |
| Single FC03 probe | 61117b3 | 1 | 12 | 1 | 0 | 0 | PASS |
| Independent functional | 61117b3 | 43 | 2246 | 28 | 9 | 3 | PASS |
| Initial endurance | 61117b3 | 10043 | 427073 | 5089 | 4948 | 2 | PASS |
| Final regression | b005473 | 10043 | 427073 | 5089 | 4948 | 2 | PASS |

Probe request: `00 01 00 00 00 06 01 03 00 00 00 01`; response: `00 01 00 00 00 05 01 03 02 10 00`. Host verifies complete ADU bytes.

Each suite covers FC03/04 up to 125 registers, FC06, FC16 up to 123 registers, split offsets 1..11 for FC03 and 63/64/65/127/128/255/258 for FC16, eight coalesced requests, Unit IDs 0/1/255, exception codes 01/02/03 and final readback of all 128 Holding Registers. Host split offsets are byte-stream stimulus, not measured physical USB packet boundaries.

Both endurance runs have the same seed 20261207, 43 functional/readback and 10000 randomized transactions each, no automatic retry or unexpected response. Each Watch reports received_frames=published_responses=tx_reserved=tx_published=10043, valid_requests=10040, exceptions=6, staged_bytes=0, and all unexpected fault counters zero. 5089+4948+6=10043. Three exceptions fail in model range checks and three in PDU preparation; valid_requests includes the former. Final regression additionally has zero recovery/fence/session reset and zero TX lifecycle invalidation/retirement counters. Same seed and identical counters do not imply independent statistical trials or proved timing equivalence.

## 4. Fault fences and reconnect

Initial permanent-fence implementation (61117b3): invalid Protocol ID, Length=1, Length=255 and incomplete ADU timeout all produced expected silence on malformed and subsequent valid requests. Separate Watch evidence for the two invalid length cases is unavailable. Timeout Watch: active=0, fenced=1, fence_reason=2, RX/fed=21 (12+9), reads=1, writes=0, tx_published=1, core.timeouts=1, last_core_status=6, session_resets=0. Physical disconnect and reconnect with permanent fence also produced silence, RX/fed=12, reads=1, writes=0, tx_published=1, active=0, fenced=1, fence_reason=1, session_resets=0.

Recovery revision 6dfdca4 separates generation (changes on lifecycle invalidation) from class_epoch (increments only on CDC Class Init). Recovery requires a new class, reset RX, no outstanding producer reservation, no revoked/new-class/quarantined TX and TX_IDLE. Staged suffix is dropped, then core reset preserves diagnostic counters and RAM registers. Same-class resume or COM close/open alone is not sufficient. No automatic replay. Host closes old handle, physically reconnects and sends fresh ADUs. This is the tested bench premise, not proof of stale host FIFO elimination or production authorization.

| Recovery scenario | RX/fed bytes | Frame errors | Timeouts | Fence reason | Result |
| --- | --- | ---: | ---: | ---: | --- |
| Idle physical reconnect | 72/72 | 0 | 0 | 1 | PASS |
| Invalid Protocol ID then reconnect | 84/78 | 1 | 0 | 2 | PASS |
| Assembly timeout then reconnect | 81/81 | 0 | 1 | 2 | PASS |

All three runs: generation=4, class_epoch=2, recoveries=fence_count=core.session_resets=1, active=1, fenced=0, reads=4, writes=2, tx_published=6, staged_bytes=port_faults=transport_faults=0. RAM marker 0xCAFE survives. In both fault-recovery runs, rejected writes leave register 1 at 0x1001, then fresh write/readback succeeds. Protocol error consumes six-byte header and drops six-byte suffix. Timeout consumes nine-byte partial request. No MCU reset within any run.

## 5. Sustained backpressure

Host [690917d](https://github.com/sajjadiam/stm32g0b1-motor-controller/commit/690917d5afd06ab29db488708e64e3161ef7830d), recovery firmware 6dfdca4. 1024 pipelined FC03/04 reads of 125 registers; 12288 request bytes and 265216 response bytes, plus two independent probes. Application read pause 500 ms, observed Windows queued RX=12432 bytes.

All 1026 responses verified byte-exact and in order. Watch: rx_bytes=fed_bytes=12312; reads=received_frames=valid_requests=tx_reserved=tx_published=published_responses=1026; writes=staged_bytes=port_faults=fenced=0; tx_waits=core.tx_waits=23502 (0x5BCE); no unexpected core fault, reset or cancellation. Demonstrates actual reserve backpressure and eventual lossless progress for this workload. WAIT is a count of temporary attempts, not stall duration, CPU utilization or WCET. Application read pause alone is not evidence of physical USB IN stall.

## 6. Disconnect during TX

Final firmware b005473 instruments cumulative invalidated_claims, invalidated_wait_ack and retired_claims in the actual Port ownership state machine, snapshot on fence/recovery. The host submits 80 read-only requests (960 B, potential 20720 B responses) and pauses reading; Windows queued RX=12432 B. It physically disconnects/reconnects without MCU reset and checks the RAM marker, unchanged target register, fresh write and readback using distinct transaction IDs.

| Watch counter | Observed |
| --- | ---: |
| invalidated_claims / invalidated_wait_ack / retired_claims | 1 / 1 / 1 |
| active / fenced / generation / class_epoch | 1 / 0 / 4 / 2 |
| recoveries / fence_count / session_resets | 1 / 1 / 1 |
| fence_reason | 1 |
| rx_bytes / fed_bytes / staged_bytes | 712 / 696 / 0 |
| reads / writes | 55 / 2 |
| tx_reserved / tx_published | 57 / 57 |
| received_frames / valid_requests / published_responses | 58 / 57 / 57 |
| tx_waits / core.tx_waits | 85447 / 85447 |
| port_faults / transport_faults / tx_cancelled | 0 / 0 / 0 |

All other core error counters zero. 16-byte RX/feed difference is consistent with discarded staged suffix; 696/12=58 complete requests and 55+2=57 published responses, consistent with one pending request invalidated. Not all 80 host-submitted requests were admitted. Interrupted pipeline responses intentionally not drained or verified and excluded from successful transaction totals. The three lifecycle counters prove software WAIT_ACK claim invalidation and retirement in a fresh class, not the physical timing of a USB packet or ACK. Host post-reconnect validation PASS.

## 7. Reproduction

From the consumer at the applicable revision, rebuild existing TEST_USB, select MBAP mode, reset MCU before each independent run and use the actual enumerated port. During manual disconnect keep MCU powered and running. For permanent fence disconnect use g_usb_modbus_reconnect=0 before initialization; recovery tests require 1.

```sh
python tests/host/USB_Port/modbus_mbap.py COM8 --probe
python tests/host/USB_Port/modbus_mbap.py COM8
python tests/host/USB_Port/modbus_mbap.py COM8 --count 10000
python tests/host/USB_Port/modbus_mbap.py COM8 --fault protocol
python tests/host/USB_Port/modbus_mbap.py COM8 --fault length-small
python tests/host/USB_Port/modbus_mbap.py COM8 --fault length-large
python tests/host/USB_Port/modbus_mbap.py COM8 --fault timeout
python tests/host/USB_Port/modbus_mbap.py COM8 --disconnect
python tests/host/USB_Port/modbus_mbap.py COM8 --reconnect
python tests/host/USB_Port/modbus_mbap.py COM8 --reconnect-fault protocol
python tests/host/USB_Port/modbus_mbap.py COM8 --reconnect-fault timeout
python tests/host/USB_Port/modbus_mbap.py COM8 --backpressure
python tests/host/USB_Port/modbus_mbap.py COM8 --disconnect-tx
```

Check g_usb_modbus_test and its core/tx_lifecycle members against the relevant evidence above. Silence-only tests require Watch or later readback to establish absence of model side effects.

## 8. CI and combined evidence

Final consumer firmware CI: [CDC boundary and Port regression](https://github.com/sajjadiam/stm32g0b1-motor-controller/actions/runs/47831328018), [B1 host](https://github.com/sajjadiam/stm32g0b1-motor-controller/actions/runs/47831328273), [Port host](https://github.com/sajjadiam/stm32g0b1-motor-controller/actions/runs/47831328008), [four-target ARM](https://github.com/sajjadiam/stm32g0b1-motor-controller/actions/runs/47831327923), [RS485 ARM](https://github.com/sajjadiam/stm32g0b1-motor-controller/actions/runs/47831328036), all PASS. These are software compile/model checks, not physical HIL.

| Selected counted campaigns | Transactions |
| --- | ---: |
| [RTU six suite/endurance runs](stm32g0-rs485-hil-2026-12-07.md) | 24156 |
| USB initial and final endurance (2 x 10043) | 20086 |
| USB sustained pipeline including two probes | 1026 |
| Total | 45268 |

Zero unexpected host failures in these campaigns; 30 intentional RTU silences included. Of the total, 44000 randomized transactions, 242 functional/readback and 1026 pipeline/probe transactions. Independent functional/probe, fault/reconnect, timing and interrupted pipeline runs are excluded. This is not a BER, throughput, reliability certification or independent-trial statistical guarantee.

## 9. Remaining qualification gates

- Isolated USB MBAP functional, endurance, actual reserve backpressure, timeout and selected protocol fault recovery, physical reconnect and interrupted TX ownership: HIL PASS.
- Invalid lengths 1/255: host silence only; independent Watch/readback evidence still missing.
- Physical suspend/resume, disconnect with partial parser before timeout, repeated lifecycle races, stale host data boundary, on-wire USB packet/ACK timing: OPEN.
- Actual linked Flash/RAM, stack watermark, service/IRQ WCET, latency/throughput and scheduling under motor load: OPEN.
- Concurrent USB and RS485, shared model ownership and application authorization/safety: OPEN.
- Exact RTU boundary/guard qualification remains OPEN as documented separately.

Production runtime remains HOLD. No board driver, core source, ABI or feature configuration is changed in embmodbus by this report. Retain the [USB binding contract](../ports/usb/README.md) as the production acceptance criteria.

References: [Modbus specifications](https://www.modbus.org/modbus-specifications), [USB-IF CDC specifications](https://www.usb.org/documents?search=CDC), [ST STM32G0x1 documentation](https://www.st.com/en/microcontrollers-microprocessors/stm32g0x1/documentation.html).
