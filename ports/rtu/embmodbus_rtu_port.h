/** @file embmodbus_rtu_port.h
 * @brief Portable RTU board adapter; not a new core API.
 */
#ifndef EMBMODBUS_RTU_PORT_H
#define EMBMODBUS_RTU_PORT_H

#include "embmodbus.h"

#if EMBMODBUS_CFG_ENABLE_RTU
/** @brief Ordered receive token (0..255 are UART data). */
typedef enum {
    EMBMODBUS_PORT_GAP15 = 256, /**< Ordered t1.5 silence token. */
    EMBMODBUS_PORT_GAP35, /**< Ordered t3.5 silence token. */
    EMBMODBUS_PORT_RX_FAULT /**< Ordered receive-fault token. */
} embmodbus_port_event_t;

/** @brief Short critical section; return/restore interrupt state.
 * @param[in] user Board context.
 * @return Interrupt or synchronization state to restore.
 */
typedef uintptr_t (*embmodbus_port_lock_fn)(void *user);
/** @brief Restore the state saved by the matching lock callback.
 * @param[in] user Board context.
 * @param[in] key State returned by lock.
 */
typedef void (*embmodbus_port_unlock_fn)(void *user, uintptr_t key);

/** @brief Claim a still-valid response window and accept TX storage.
 * Called with RX event publishers masked; bounded, no waits or reentry.
 * On false, no hardware may reference the buffer. Must check actual line/start
 * activity since request end, not just queue state or UART IDLE. On true the
 * board owns the buffer until tx_poll reports quiescence. It must start on
 * time or cancel safely, and must handle DE/RE and any DMA/USART faults.
 * @param[in] user Board context.
 * @param[in] data Reserved TX bytes.
 * @param[in] length ADU length in bytes.
 * @return True if ownership is accepted, false otherwise.
 */
typedef bool (*embmodbus_port_tx_start_fn)(void *user, const uint8_t *data, size_t length);

/** @brief WAIT = still owned; OK = wire TC + turnaround and memory released;
 * TRANSPORT_FAULT = stopped safely, memory released, receiver recoverable.
 * Any other result is a contract violation; adapter retains the buffer.
 * @param[in] user Board context.
 * @return TX ownership and completion status.
 */
typedef embmodbus_status_t (*embmodbus_port_tx_poll_fn)(void *user);

/** @brief Configuration copied at init; all storage is caller-owned.
 * rx, tx and events must not overlap. Board callbacks and storage outlive port.
 */
typedef struct {
    uint8_t unit_id; /**< Unit address byte. */
    uint8_t *rx; /**< Caller-owned RX assembly storage. */
    size_t rx_capacity; /**< RX assembly storage capacity in bytes. */
    uint8_t *tx; /**< Caller-owned TX response storage. */
    size_t tx_capacity; /**< TX storage capacity in bytes. */
    uint16_t *events; /**< Caller-owned ordered RX token ring. */
    size_t event_capacity; /**< Number of uint16_t entries in the RX ring. */
    embmodbus_model_t model; /**< Application data-model callbacks. */
    void *board; /**< Opaque board callback context. */
    embmodbus_port_lock_fn lock; /**< Enter bounded RX publisher critical section. */
    embmodbus_port_unlock_fn unlock; /**< Restore matching critical-section state. */
    embmodbus_port_tx_start_fn tx_start; /**< Board TX admission and ownership callback. */
    embmodbus_port_tx_poll_fn tx_poll; /**< Board TX completion and ownership callback. */
} embmodbus_port_config_t;

/** @brief Caller-allocated; fields private. One owner plus serialized RX ISR producers.
 * Critical sections must exclude every RX publisher and provide compiler/memory
 * ordering for shared storage. On SMP provide equivalent bounded synchronization;
 * this reference adapter is intended for single-core IRQ masking, not spinlocks.
 */
typedef struct {
    embmodbus_t server; /**< Embedded portable server context. */
    embmodbus_port_config_t cfg; /**< Copied instance or port configuration. */
    size_t head; /**< Next ring insertion index. */
    size_t tail; /**< Next ring removal index. */
    size_t count; /**< Number of queued RX tokens. */
    bool overflow; /**< RX ring integrity lost; recovery required. */
    bool pending; /**< Owner has a pending core service step. */
    bool reserved; /**< Exclusive unpublished TX reservation exists. */
    bool in_flight; /**< Board still owns the TX buffer. */
    bool fault; /**< Latched transport fault. */
    bool initialized; /**< Successful port initialization. */
    bool reset_pending; /**< Owner-only recovery barrier; never read by ISR. */
} embmodbus_port_t;

/** @brief Initialize inactive storage with hardware quiescent and RX IRQs fenced.
 * @param[out] port Inactive caller-owned port storage.
 * @param[in] cfg Configuration copied on initialization.
 * @return Initialization status.
 */
embmodbus_status_t embmodbus_port_init(embmodbus_port_t *port,
    const embmodbus_port_config_t *cfg);

/** @brief ISR or serialized producer: publish one already ordered wire event.
 * False means rejected; overflow latches until owner drains/discards the queue.
 * Board must produce a fresh, valid GAP35 after overflow recovery. No core calls.
 * @param[in,out] port Initialized port.
 * @param[in] token UART byte or ordered event token.
 * @return True if accepted, false if rejected.
 */
bool embmodbus_port_rx_event(embmodbus_port_t *port, uint16_t token);

/** @brief Owner: poll TX once, consume at most budget tokens, execute <=1 request.
 * No waiting. Call regularly; use an independent board clock for wire events.
 * Returns WAIT if TX still owned or service cannot advance. Budget must be nonzero.
 * After reset returns WAIT, service only polls TX; no RX delivery or model calls.
 * A quiescent TX returns OK (or TRANSPORT_FAULT on a latched fault); the owner
 * must call reset again before resuming normal service.
 * @param[in,out] port Initialized port.
 * @param[in] now_us Owner clock in microseconds, modulo 2^32.
 * @param[in] budget Maximum number of RX tokens to consume.
 * @return Port service status.
 */
embmodbus_status_t embmodbus_port_service(embmodbus_port_t *port,
    uint32_t now_us, size_t budget);

/** @brief Owner: initiate or finish reset with all RX producers fenced.
 * TX may still be owned on entry. WAIT latches the recovery barrier and retains
 * TX ownership; call service to poll completion, then retry reset.
 * Keep RX producers fenced until reset succeeds and discard old pending IRQs.
 * Re-establish a fresh wire-level GAP35 before accepting new RTU frames.
 * @param[in,out] port Initialized port with RX publishers fenced.
 * @return Reset status; WAIT retains transport ownership.
 */
embmodbus_status_t embmodbus_port_reset(embmodbus_port_t *port);
#endif
#endif
