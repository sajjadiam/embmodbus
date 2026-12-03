/** @file embmodbus_rtu.h
 * @brief Private, role-neutral RTU framing interface.
 */
#ifndef EMBMODBUS_RTU_H
#define EMBMODBUS_RTU_H
#include "embmodbus_internal.h"
#if EMBMODBUS_CFG_ENABLE_RTU
/* Borrowed view of framing state, not a Server or Client context. */
typedef struct {
    embmodbus_state_t *state;
    size_t *used;
    uint8_t *rx;
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t *diag;
#endif
} embmodbus_rtu_rx_t;

embmodbus_feed_result_t embmodbus_rtu_feed(const embmodbus_rtu_rx_t *ctx,
    const uint8_t *data, size_t length);
embmodbus_status_t embmodbus_rtu_handle_event(const embmodbus_rtu_rx_t *ctx,
    embmodbus_rtu_event_t event);
void embmodbus_rtu_seal(uint8_t *adu, size_t pdu_length, uint8_t unit_id);
#endif
#endif
