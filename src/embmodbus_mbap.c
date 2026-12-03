/** @file embmodbus_mbap.c
 * @brief Bounded stream framing with explicit session-fault recovery.
 */
#include "embmodbus_mbap.h"
#include <string.h>
#if EMBMODBUS_CFG_ENABLE_MBAP
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
#define COUNT(rx, field) (++(rx)->diag->field)
#else
#define COUNT(rx, field) ((void)(rx))
#endif

/* Discard a session with no reliable next-frame boundary. */
static void fail(const embmodbus_mbap_rx_t *rx)
{
    *rx->used = 0u;
    *rx->expected = 0u;
    *rx->state = EMBMODBUS_STATE_SESSION_FAULT;
}

/* Check the total assembly deadline, including unsigned clock wrap. */
embmodbus_status_t embmodbus_mbap_check_time(const embmodbus_mbap_rx_t *rx, uint32_t now_us)
{
    if (*rx->state == EMBMODBUS_STATE_RX &&
        (uint32_t)(now_us - *rx->started_us) >= rx->timeout_us) {
        COUNT(rx, timeouts);
        fail(rx);
        return EMBMODBUS_TIMEOUT;
    }
    return EMBMODBUS_OK;
}

/* Copy a bounded prefix into the caller's assembly buffer. */
static size_t append(const embmodbus_mbap_rx_t *rx, const uint8_t *data,
    size_t length, size_t target)
{
    const size_t remaining = target - *rx->used;
    const size_t n = length < remaining ? length : remaining;
    if (n != 0u) {
        memcpy(rx->rx + *rx->used, data, n);
        *rx->used += n;
    }
    return n;
}

/* Check a complete six-byte prefix before trusting its length. */
static bool header_valid(const embmodbus_mbap_rx_t *rx)
{
    const uint16_t len = embmodbus_be16_get(rx->rx + 4u);
    if (embmodbus_be16_get(rx->rx + 2u) != 0u || len < 2u || len > 254u) {
        return false;
    }
    *rx->expected = 6u + (size_t)len;
    return true;
}

/* Consume at most one ADU; leave subsequent bytes with the caller. */
embmodbus_feed_result_t embmodbus_mbap_feed(const embmodbus_mbap_rx_t *rx,
    const uint8_t *data, size_t length, uint32_t now_us)
{
    embmodbus_feed_result_t result = {embmodbus_mbap_check_time(rx, now_us), 0u};
    if (result.status != EMBMODBUS_OK) {
        return result;
    }
    if (*rx->state == EMBMODBUS_STATE_PENDING) {
        return (embmodbus_feed_result_t){EMBMODBUS_WAIT, 0u};
    }
    if (length == 0u) {
        return result;
    }
    if (*rx->state == EMBMODBUS_STATE_IDLE) {
        *rx->started_us = now_us;
        *rx->state = EMBMODBUS_STATE_RX;
    }
    if (*rx->expected == 0u) {
        result.consumed = append(rx, data, length, 6u);
        if (*rx->used < 6u) {
            return result;
        }
        if (!header_valid(rx)) {
            COUNT(rx, frame_errors);
            fail(rx);
            result.status = EMBMODBUS_FRAME_ERROR;
            return result;
        }
    }
    result.consumed += append(rx, data + result.consumed,
        length - result.consumed, *rx->expected);
    if (*rx->used == *rx->expected) {
        *rx->state = EMBMODBUS_STATE_PENDING;
        COUNT(rx, received_frames);
    }
    return result;
}

/* Seal a caller-reserved ADU containing its PDU at offset seven. */
void embmodbus_mbap_seal(uint8_t *adu, size_t pdu_length, uint16_t tid, uint8_t unit)
{
    embmodbus_be16_put(adu, tid);
    embmodbus_be16_put(adu + 2u, 0u);
    embmodbus_be16_put(adu + 4u, (uint16_t)(pdu_length + 1u));
    adu[6] = unit;
}
#endif
