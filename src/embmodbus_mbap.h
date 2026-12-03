/** @file embmodbus_mbap.h
 * @brief Private role-neutral MBAP framing interface.
 */
#ifndef EMBMODBUS_MBAP_H
#define EMBMODBUS_MBAP_H
#include "embmodbus_internal.h"
#if EMBMODBUS_CFG_ENABLE_MBAP
/** @brief Borrowed MBAP assembly state and caller-owned receive storage.
 * @note Pointers and storage must remain valid during framing calls.
 */
typedef struct {
    embmodbus_state_t *state; /**< Current framing and request lifecycle state. */
    size_t *used; /**< Number of assembly or response bytes in use. */
    size_t *expected; /**< Borrowed expected MBAP ADU length. */
    uint32_t *started_us; /**< Borrowed assembly start timestamp in microseconds. */
    uint32_t timeout_us; /**< Total assembly deadline in microseconds. */
    uint8_t *rx; /**< Caller-owned RX assembly storage. */
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t *diag; /**< Per-instance diagnostics, when enabled. */
#endif
} embmodbus_mbap_rx_t;
/** @brief Check the total partial-ADU assembly deadline.
 * @param[in] rx Borrowed mutable framing state.
 * @param[in] now_us Owner clock in microseconds, modulo 2^32.
 * @retval EMBMODBUS_OK No expired partial ADU.
 * @retval EMBMODBUS_TIMEOUT Partial assembly expired; enter session fault.
 * @note Pending complete ADUs are not subject to the assembly deadline.
 */
embmodbus_status_t embmodbus_mbap_check_time(const embmodbus_mbap_rx_t *rx, uint32_t now_us);
/** @brief Consume at most one MBAP ADU from an arbitrary stream fragment.
 * @param[in] rx Borrowed mutable framing state and RX storage.
 * @param[in] data Non-overlapping input span borrowed during the call.
 * @param[in] length Available input bytes.
 * @param[in] now_us Owner clock in microseconds, modulo 2^32.
 * @return Framing status and consumed prefix length in bytes.
 * @pre Caller validates arguments, excludes faulted sessions and serializes access.
 * @note Invalid PID or length faults the session; unconsumed bytes remain with the caller.
 */
embmodbus_feed_result_t embmodbus_mbap_feed(const embmodbus_mbap_rx_t *rx,
    const uint8_t *data, size_t length, uint32_t now_us);
/** @brief Seal a reserved MBAP ADU with transaction, protocol, length and unit fields.
 * @param[in,out] adu Writable ADU containing its PDU at byte offset seven.
 * @param[in] pdu_length PDU length in bytes (1..253).
 * @param[in] tid Transaction identifier.
 * @param[in] unit Unit identifier byte.
 * @pre ADU capacity is at least pdu_length + 7 bytes.
 */
void embmodbus_mbap_seal(uint8_t *adu, size_t pdu_length, uint16_t tid, uint8_t unit);
#endif
#endif
