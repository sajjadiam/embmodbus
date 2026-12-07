# STM32G0B1 USART5 integration contract and HIL status (not a board driver)

The generic RTU reference adapter is implemented and host-tested in `../rtu/`. The consuming firmware has implemented and tested an isolated RTU binding on existing TEST_RS485. See [physical RS485 HIL evidence, 2026-12-07](../../docs/stm32g0-rs485-hil-2026-12-07.md). This repository still contains no STM32 register driver or board firmware; the contract below includes open qualification requirements.

For the same consumer's existing TEST_USB target, see [USB CDC MBAP HIL evidence](../../docs/stm32g0-usb-mbap-hil-2026-12-07.md) and the [USB binding contract](../usb/README.md). Both isolated transports passed their reported functional/endurance campaigns; simultaneous operation and production qualification remain open.

## Primary evidence

- ST DS13560 Rev 6 (February 2026), USART capability table p. 33; pin assignment and alternate functions tables pp. 50, 54, 58–59: https://www.st.com/resource/en/datasheet/stm32g0b1cb.pdf
- RM0444 Rev 6, USART capability table p. 987, word length/parity pp. 990 and 1038, TC flag p. 1058, DE timing p. 1040: https://www.st.com/resource/en/reference_manual/rm0444-stm32g0x1-advanced-armbased-32bit-mcus-stmicroelectronics.pdf
- ST documentation index lists ES0548 Rev 4 dated 2026-09-30: https://www.st.com/en/microcontrollers-microprocessors/stm32g0x1/documentation.html. The directly opened errata PDF returned older Rev 3 (October 2022); Rev 4 USART excerpts were indexed. Full Rev 4 inspection and silicon revision matching are still required.
- Modbus over Serial Line Specification V1.02: https://www.modbus.org/modbus-specifications.

DS13560 states USART5 supports DMA and driver enable but does not support receiver timeout, dedicated Modbus features or auto baud. Candidate LQFP48 pins are PB0/PB1 AF8 (TX/RX), PB3/PB4 AF3 (TX/RX), PB5 AF8 (DE). The actual consumer board uses PB3/PB4 AF3 and PB5 AF8, with THVD1450 and tied DE/nRE. Other listed multiplexings are candidates, not board assignments. Check ADC/PWM/SPI resource allocation first. USART5's external RS485 transceiver uses separate TX/RX unless the actual circuit says otherwise; RS485 half duplex is not the USART single-wire HDSEL configuration.

For 8E1 the configured STM32 word length includes parity: 9-bit word length with even parity; 8N2 uses 8-bit word length, no parity, two stop bits. Actual baud and oscillator tolerances must be accounted for. FIFO/batching must not hide character timing. Start with RX interrupt, not circular DMA with IDLE-only framing; consider DMA for TX once timing is measured.

## RX timing contract

The reference port consumes ordered tokens: UART byte 0..255, GAP15, GAP35, RX_FAULT. USART5 has no RTO. A free-running hardware timer plus a verified start-bit/stop-bit observation or a bounded timestamp scheme is needed. Timer/USART ISR ordering is insufficient by itself: a start bit can arrive before t3.5 but RXNE be asserted after t3.5. Never emit a premature GAP35 on that basis.

Possible hardware implementation choices, subject to pin routing and measured error:

1. Capture start-bit timing through an independent RO input path / suitable hardware trigger and combine it with UART receive status. Reject capture overruns; distinguish data transitions from start bits. A GPIO alternate function does not automatically connect the same pad to two peripheral input channels.
2. If using RXNE-based timestamps, account for character time and bounded timestamp/IRQ/baud error; do not subtract a nominal character time from arbitrary software timestamps and call it exact. A delayed end-of-frame decision can let an in-progress character complete; the delay and any uncertainty guard band must be measured and documented. Ambiguous intervals are discarded or flagged, not treated as proven valid framing. Demonstrate interoperability at the minimum legal gaps before claiming compliance.

For exact timestamps, silence is start(next) - end(previous), with wrap-safe unsigned subtraction. If using same-phase completion timestamps, nominal silence is delta - Tchar; include actual sampling offset and latency uncertainty. Test the gap at threshold minus/equal/plus one timer tick, RX start just before boundary with completion after, initial idle, timer wrap, parity/framing/noise/overrun, capture overflow, and back-to-back characters at maximum configured baud. Publish events in physical order; do not emit duplicate gap events in idle. Do not mask interrupts for longer than the required RX service bounds.

For 115200 baud at 11 bits, character duration is about 95.49 us; 64 MHz gives about 6111 core cycles per character, not the available IRQ budget. Motor control IRQs, nesting, clock error, timer resolution and interrupt-disabled durations must be measured separately. No production CPU load estimate is claimed.

## TX binding

The board `tx_start` callback is called under a short critical section. It must check the current response window against observed receive/start activity since the associated request boundary, not just queue-empty/IDLE; return false if unsafe and hold no memory reference on rejection. Start must accept ownership or refuse without waiting. The board may use hardware DE (if routed) or GPIO DE/RE. GPIO DE path:

1. Claim the idle bus for the response, prevent RX echo from entering the protocol stream, assert DE with correct polarity and receiver handling.
2. Wait asynchronously for transceiver driver-enable setup (hardware timer/state transition, no spin/delay), then start TX DMA or bounded TXE interrupt service. Recheck/cancel a stale TX window before first byte.
3. DMA TC only means memory transfer finished; wait for USART TC for the last stop bit. Ensure stale TC flags are handled before starting a new transfer.
4. Hold DE as required by the actual transceiver, release DE, return to receive; ensure the next incoming frame obeys RTU silence measured from the physical end of transmission. Suppress local echo, but do not suppress genuine incoming traffic after the legal boundary. Board reports OK from `tx_poll` only after no hardware/driver reference remains and turnaround is complete. A failed transfer must quiesce hardware before reporting TRANSPORT_FAULT; if cancellation is in progress, report WAIT.

Hardware DE uses DEAT/DEDT in oversampling sample units; derive configuration from actual baud and transceiver datasheet. No guessed DE timing. DMA completion, TC, DE/RE and wire-gap correctness must be observed with a logic analyzer. A normal transmit completion must not be reported as RX_FAULT.

## Board inputs / acceptance gate

Confirmed bench inputs and physical HIL results are recorded in the linked report: THVD1450, USART5 pin map, 64 MHz clock, TIM2 1 MHz, five baud rates with 8E1 and 115200 8N2. Still required for production: timer/capture resource allocation, IRQ priorities and motor-control constraints, final toolchain/Cube device package and silicon revision, calibrated wire/IRQ measurements, actual resource usage and loaded operation. A compatible user-supplied existing ring/TX pool may bind to the core directly instead of adopting the reference port.

Acceptance: real board register initialization and IRQ/DMA source reviewed and cross-built with ST CMSIS/device headers; measure wire timestamps/thresholds, DE relative to first start and last stop, error recovery and long-run communication with independent Modbus client. Check termination, fail-safe biasing, ground reference and transceiver common-mode/EMI separately. The isolated functional/endurance and selected fault recovery gates have passed; full Phase 4 hardware qualification remains open, including exact legal gap boundaries and physical DE/RE timing under load.
