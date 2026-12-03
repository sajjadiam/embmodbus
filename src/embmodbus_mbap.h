/** @file embmodbus_mbap.h
 * @brief Private role-neutral MBAP framing interface.
 */
#ifndef EMBMODBUS_MBAP_H
#define EMBMODBUS_MBAP_H
#include "embmodbus_internal.h"
#if EMBMODBUS_CFG_ENABLE_MBAP
typedef struct {
    embmodbus_state_t *state;
    size_t *used;
    size_t *expected;
    uint32_t *started_us;
    uint32_t timeout_us;
    uint8_t *rx;
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t *diag;
#endif
} embmodbus_mbap_rx_t;
embmodbus_status_t embmodbus_mbap_check_time(const embmodbus_mbap_rx_t *rx, uint32_t now_us);
embmodbus_feed_result_t embmodbus_mbap_feed(const embmodbus_mbap_rx_t *rx,
    const uint8_t *data, size_t length, uint32_t now_us);
void embmodbus_mbap_seal(uint8_t *adu, size_t pdu_length, uint16_t tid, uint8_t unit);
#endif
#endif
