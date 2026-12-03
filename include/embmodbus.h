/** @file embmodbus.h
 * @brief Portable C11 Modbus server interface.
 * All operations run in the serialized instance owner context, never in an ISR.
 * No operation waits for I/O, time, a lock, or buffer capacity.
 */
#ifndef EMBMODBUS_H
#define EMBMODBUS_H

#include "embmodbus_config.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>

/** @brief Maximum PDU size in bytes.
 */
#define EMBMODBUS_PDU_MAX       253u
/** @brief Maximum RTU ADU size in bytes.
 */
#define EMBMODBUS_RTU_ADU_MAX   256u
/** @brief Maximum MBAP ADU size in bytes.
 */
#define EMBMODBUS_MBAP_ADU_MAX  260u
/** @brief Default Modbus TCP port number.
 */
#define EMBMODBUS_TCP_PORT      502u
/** @brief Maximum FC03/FC04 register quantity.
 */
#define EMBMODBUS_READ_MAX      125u
/** @brief Maximum FC16 register quantity.
 */
#define EMBMODBUS_WRITE_MAX     123u

_Static_assert(CHAR_BIT == 8, "8-bit bytes required");
_Static_assert(SIZE_MAX >= EMBMODBUS_MBAP_ADU_MAX, "size_t too small");

/** @brief Library status, not a wire exception code. */
typedef enum {
    EMBMODBUS_OK = 0,
    EMBMODBUS_WAIT,
    EMBMODBUS_INVALID_ARGUMENT,
    EMBMODBUS_INVALID_STATE,
    EMBMODBUS_FRAME_ERROR,
    EMBMODBUS_CRC_ERROR,
    EMBMODBUS_TIMEOUT,
    EMBMODBUS_SESSION_LOST,
    EMBMODBUS_TRANSPORT_FAULT
} embmodbus_status_t;

/** @brief Framing protocol selected independently for each instance. */
typedef enum {
    EMBMODBUS_RTU = 0,
    EMBMODBUS_MBAP
} embmodbus_mode_t;

/** @brief Logical register table, independent of application storage. */
typedef enum {
    EMBMODBUS_HOLDING = 0,
    EMBMODBUS_INPUT
} embmodbus_table_t;

/** @brief Data-model results; a failed write must have no side effects. */
typedef enum {
    EMBMODBUS_MODEL_OK = 0,
    EMBMODBUS_MODEL_ILLEGAL_ADDRESS,
    EMBMODBUS_MODEL_FAILURE
} embmodbus_model_result_t;

/** @brief Ordered RTU receive events, based on wire-level silence. */
typedef enum {
    EMBMODBUS_RTU_GAP_15 = 0,
    EMBMODBUS_RTU_GAP_35,
    EMBMODBUS_RTU_RX_FAULT
} embmodbus_rtu_event_t;

/** @brief Feed status and number of caller input bytes accepted. */
typedef struct {
    embmodbus_status_t status;
    size_t consumed;
} embmodbus_feed_result_t;

/** @brief Validated request metadata; valid for callback duration only. */
typedef struct {
    embmodbus_mode_t mode;
    embmodbus_table_t table;
    uint16_t address;
    uint16_t quantity;
    uint16_t transaction_id; /**< MBAP only; zero for RTU. */
    uint8_t unit_id;
    uint8_t function;
    bool broadcast; /**< True only for RTU broadcast. */
} embmodbus_request_t;

/** @brief Write-only register destination; internal bytes are big endian.
 * Use embmodbus_regs_set; do not retain the view or its storage.
 */
typedef struct {
    uint8_t *bytes;
    uint16_t quantity;
} embmodbus_regs_out_t;

/** @brief Read-only register source; use embmodbus_regs_get. */
typedef struct {
    const uint8_t *bytes;
    uint16_t quantity;
} embmodbus_regs_in_t;

/** @brief Exclusive TX reservation, owned by transport, borrowed by core. */
typedef struct {
    uint8_t *data;
    size_t capacity;
    void *cookie; /**< Opaque transport token; NULL may be valid. */
} embmodbus_tx_t;

/** @brief RTU thresholds in microseconds (rounded up). */
typedef struct {
    uint32_t t15_us;
    uint32_t t35_us;
} embmodbus_rtu_timing_t;

/** @brief Per-instance counters; wrap modulo 2^32. */
typedef struct {
    uint32_t received_frames;
    uint32_t valid_requests;
    uint32_t published_responses;
    uint32_t crc_errors;
    uint32_t frame_errors;
    uint32_t timeouts;
    uint32_t address_mismatches;
    uint32_t exceptions;
    uint32_t rx_faults;
    uint32_t tx_waits;
    uint32_t transport_faults;
    uint32_t session_resets;
} embmodbus_diag_t;

/** @brief Read one coherent block; initialize all quantity elements on success.
 * Core clears output register bytes before the callback to prevent stale-data leaks.
 * @param[in] user Application context.
 * @param[in] request Validated callback-scoped request metadata.
 * @param[in,out] out Writable register view, valid only during the callback.
 * @return Application model result.
 */
typedef embmodbus_model_result_t (*embmodbus_read_fn)(
    void *user, const embmodbus_request_t *request, embmodbus_regs_out_t *out);

/** @brief Validate the whole block then commit atomically; failure changes nothing.
 * @param[in] user Application context.
 * @param[in] request Validated callback-scoped request metadata.
 * @param[in] in Readable register view, valid only during the callback.
 * @return Application model result.
 */
typedef embmodbus_model_result_t (*embmodbus_write_fn)(
    void *user, const embmodbus_request_t *request, const embmodbus_regs_in_t *in);

/** @brief Return OK with exclusive capacity >= required; WAIT with no reservation;
 * otherwise return SESSION_LOST or TRANSPORT_FAULT. No overlapping RX storage.
 * @param[in] user Transport context.
 * @param[in] required Minimum capacity in bytes.
 * @param[out] tx Exclusive reservation on success.
 * @return Reservation status.
 */
typedef embmodbus_status_t (*embmodbus_tx_reserve_fn)(
    void *user, size_t required, embmodbus_tx_t *tx);

/** @brief Publish once; consumes reservation on every return, including faults.
 * Return OK, SESSION_LOST or TRANSPORT_FAULT, never WAIT. OK means accepted,
 * not physically transmitted. Transport owns payload lifetime after this call.
 * @param[in] user Transport context.
 * @param[in] tx Reservation to consume.
 * @param[in] used Number of initialized ADU bytes to publish.
 * @return Publish status.
 */
typedef embmodbus_status_t (*embmodbus_tx_publish_fn)(
    void *user, const embmodbus_tx_t *tx, size_t used);

/** @brief Release an unpublished reservation exactly once, without waiting.
 * @param[in] user Transport context.
 * @param[in] tx Unpublished reservation to release.
 */
typedef void (*embmodbus_tx_abort_fn)(void *user, const embmodbus_tx_t *tx);

/** @brief Application callback table, copied during init. */
typedef struct {
    void *user;
    embmodbus_read_fn read;
    embmodbus_write_fn write;
} embmodbus_model_t;

/** @brief Transport callback table, copied during init. */
typedef struct {
    void *user;
    embmodbus_tx_reserve_fn reserve;
    embmodbus_tx_publish_fn publish;
    embmodbus_tx_abort_fn abort;
} embmodbus_transport_t;

/** @brief Instance configuration; RX storage must outlive the instance. */
typedef struct {
    embmodbus_mode_t mode;
    uint8_t unit_id; /**< RTU 1..247; ignored by direct MBAP binding. */
    uint8_t *rx;
    size_t rx_capacity; /**< At least the selected framer's maximum ADU. */
    uint32_t mbap_timeout_us; /**< MBAP only, 1..INT32_MAX microseconds. */
    embmodbus_model_t model;
    embmodbus_transport_t transport;
} embmodbus_config_t;

/** @brief Internal state values; application must not mutate instance fields. */
typedef enum {
    EMBMODBUS_STATE_UNINITIALIZED = 0,
    EMBMODBUS_STATE_IDLE,
    EMBMODBUS_STATE_RX,
    EMBMODBUS_STATE_RTU_GAP,
    EMBMODBUS_STATE_RTU_DISCARD,
    EMBMODBUS_STATE_PENDING,
    EMBMODBUS_STATE_SESSION_FAULT
} embmodbus_state_t;

/** @brief Caller-allocated instance; fields are private by contract, not ABI stable.
 * Do not copy/move an initialized instance. No payload arrays embedded here.
 */
typedef struct {
    embmodbus_config_t cfg;
    embmodbus_state_t state;
    size_t rx_used;
#if EMBMODBUS_CFG_ENABLE_MBAP
    size_t mbap_expected;
    uint32_t mbap_started_us;
#endif
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t diag;
#endif
} embmodbus_t;

/** @brief API 01: Initialize inactive storage; copy cfg, borrow rx and user contexts.
 * Zero-init not required for fresh storage. RTU starts unsynchronized until GAP_35.
 * @param[out] ctx Fresh caller-owned instance storage.
 * @param[in] cfg Configuration copied on successful initialization.
 * @return Library initialization status.
 */
embmodbus_status_t embmodbus_init(embmodbus_t *ctx, const embmodbus_config_t *cfg);

/** @brief API 02: Accept up to one ADU and at most 260 input bytes per call; no model callbacks.
 * Input is borrowed only during call, must not overlap instance RX storage.
 * RTU chunks must be internally gap-free (silence <= t1.5); insert ordered gap
 * events between chunks. For MBAP, now_us is the owner clock at consumption; timeout starts at
 * first accepted byte, not last byte. Check expiry before accepting more.
 * Preserve every unconsumed byte, even on OK; consumed is the accepted prefix.
 * WAIT means pending request prevents further input. For a terminal MBAP error
 * discard the session remainder; reset only after fencing old transport state.
 * @param[in,out] ctx Initialized instance.
 * @param[in] data Input span, borrowed during the call.
 * @param[in] length Number of available input bytes.
 * @param[in] now_us Owner clock in microseconds, modulo 2^32.
 * @return Status and consumed prefix length in bytes.
 */
embmodbus_feed_result_t embmodbus_feed(
    embmodbus_t *ctx, const uint8_t *data, size_t length, uint32_t now_us);

#if EMBMODBUS_CFG_ENABLE_RTU
/** @brief API 03: Deliver an ordered RTU gap/fault event from owner context.
 * WAIT means event not accepted; do not reorder. RX_FAULT may discard pending
 * uncommitted input and enters resynchronization. GAP_35 establishes idle.
 * @param[in,out] ctx Initialized RTU instance.
 * @param[in] event Ordered wire-silence or receive-fault event.
 * @return Library status; retain an event rejected with WAIT.
 */
embmodbus_status_t embmodbus_rtu_event(embmodbus_t *ctx, embmodbus_rtu_event_t event);
#endif

/** @brief API 04: Process at most one pending request, or check MBAP timeout.
 * Reserve before any unicast data-model action. Commit and publish occur in
 * the same call. WAIT has no application side effect; never retry a failed publish.
 * Clock is modulo 2^32 microseconds; time between owner clock observations
 * must be < 2^31 us. OK may mean no pending work.
 * @param[in,out] ctx Initialized instance.
 * @param[in] now_us Owner clock in microseconds, modulo 2^32.
 * @return Library service status.
 */
embmodbus_status_t embmodbus_service(embmodbus_t *ctx, uint32_t now_us);

/** @brief API 05: Drop parser/pending state, preserve config and diagnostics.
 * Adapter must first fence the old session and its queued/in-flight TX from the
 * new session. No implicit reclaim of transport-owned buffers. RTU resyncs.
 * @param[in,out] ctx Initialized instance with old transport state fenced.
 * @return Library reset status.
 */
embmodbus_status_t embmodbus_reset(embmodbus_t *ctx);

/** @brief API 06: Write host-order value at zero-based index into output view.
 * @param[in,out] out Callback-scoped writable register view.
 * @param[in] index Zero-based register index within the view.
 * @param[in] value Host-order register value.
 * @return True on success, false for an invalid view or index.
 */
bool embmodbus_regs_set(embmodbus_regs_out_t *out, uint16_t index, uint16_t value);

/** @brief API 07: Read host-order value at zero-based index from input view.
 * @param[in] in Callback-scoped readable register view.
 * @param[in] index Zero-based register index within the view.
 * @param[out] value Destination for the host-order register value.
 * @return True on success, false for invalid arguments.
 */
bool embmodbus_regs_get(const embmodbus_regs_in_t *in, uint16_t index, uint16_t *value);

#if EMBMODBUS_CFG_ENABLE_RTU
/** @brief API 08: Calculate RTU gap thresholds from baud and total UART bits.
 * Standard profiles use 11 bits; 10-bit 8N1 is a compatibility option.
 * baud > 19200 uses fixed 750/1750 us. Reject zero/unsupported/overflow inputs.
 * @param[in] baud UART bit rate in bits per second.
 * @param[in] bits_per_char Total UART bits per character (10 or 11).
 * @param[out] out Computed silence thresholds in microseconds.
 * @return Library timing calculation status.
 */
embmodbus_status_t embmodbus_rtu_timing(
    uint32_t baud, uint8_t bits_per_char, embmodbus_rtu_timing_t *out);
#endif

#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
/** @brief API 09: Copy diagnostics in owner context; no cross-thread atomicity.
 * @param[in] ctx Initialized instance.
 * @param[out] out Caller-owned diagnostic snapshot.
 * @return Library status.
 */
embmodbus_status_t embmodbus_get_diag(const embmodbus_t *ctx, embmodbus_diag_t *out);
#endif

#endif
