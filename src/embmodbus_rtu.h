/** @file embmodbus_rtu.h
 * @brief Private, role-neutral RTU framing interface.
 */
#ifndef EMBMODBUS_RTU_H
#define EMBMODBUS_RTU_H
#include "embmodbus_internal.h"
#if EMBMODBUS_CFG_ENABLE_RTU
/** @brief Borrowed view of framing state, not a Server or Client context. */
typedef struct {
    embmodbus_state_t *state; /**< Current framing and request lifecycle state. */
    size_t *used; /**< Number of assembly or response bytes in use. */
    uint8_t *rx; /**< Caller-owned RX assembly storage. */
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t *diag; /**< Per-instance diagnostics, when enabled. */
#endif
} embmodbus_rtu_rx_t;

/** @brief Accept a bounded prefix of gap-free RTU bytes without role-specific decoding.
 * @param[in] ctx Borrowed mutable framing state and RX storage.
 * @param[in] data Readable non-overlapping input span.
 * @param[in] length Available input bytes.
 * @return Status and consumed prefix (at most 260 bytes).
 * @pre Caller validates pointers and serializes access; RX storage is at least 256 bytes.
 * @note Discarded bytes count as consumed; WAIT consumes zero.
 */
embmodbus_feed_result_t embmodbus_rtu_feed(const embmodbus_rtu_rx_t *ctx,
    const uint8_t *data, size_t length);
/** @brief Apply an ordered wire-silence or receive-fault event.
 * @param[in] ctx Borrowed mutable framing state and RX storage.
 * @param[in] event Valid ordered RTU event.
 * @return Framing status; WAIT leaves a non-fault event unconsumed.
 * @note GAP_35 validates completed ADU size and CRC; RX_FAULT may discard pending input.
 */
embmodbus_status_t embmodbus_rtu_handle_event(const embmodbus_rtu_rx_t *ctx,
    embmodbus_rtu_event_t event);
/** @brief Seal a reserved RTU ADU by writing unit ID and low-byte-first CRC.
 * @param[in,out] adu Writable ADU containing its PDU at byte offset one.
 * @param[in] pdu_length PDU length in bytes (1..253).
 * @param[in] unit_id Unit address byte; role-specific policy is external.
 * @pre ADU capacity is at least pdu_length + 3 bytes.
 */
void embmodbus_rtu_seal(uint8_t *adu, size_t pdu_length, uint8_t unit_id);
#endif
#endif
