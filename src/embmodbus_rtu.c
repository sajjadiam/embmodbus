/** @file embmodbus_rtu.c
 * @brief Role-neutral RTU framing and ordered wire-silence events.
 */
#include "embmodbus_rtu.h"
#include <string.h>

#if EMBMODBUS_CFG_ENABLE_RTU
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
#define COUNT(ctx, field) (++(ctx)->diag->field)
#else
#define COUNT(ctx, field) ((void)(ctx))
#endif

/* Drop accumulated bytes and require a new inter-frame boundary. */
static void discard(const embmodbus_rtu_rx_t *ctx)
{
    (*ctx->used) = 0u;
    (*ctx->state) = EMBMODBUS_STATE_RTU_DISCARD;
}

/* Consume bounded input; never reinterpret an invalid frame's suffix. */
embmodbus_feed_result_t embmodbus_rtu_feed(const embmodbus_rtu_rx_t *ctx,
    const uint8_t *data, size_t length)
{
    const size_t n = length > EMBMODBUS_MBAP_ADU_MAX ? EMBMODBUS_MBAP_ADU_MAX : length;
    embmodbus_feed_result_t result = {EMBMODBUS_OK, n};
    if ((*ctx->state) == EMBMODBUS_STATE_PENDING) {
        return (embmodbus_feed_result_t){EMBMODBUS_WAIT, 0u};
    }
    if (n == 0u || (*ctx->state) == EMBMODBUS_STATE_RTU_DISCARD) {
        return result;
    }
    if ((*ctx->state) == EMBMODBUS_STATE_RTU_GAP || n > EMBMODBUS_RTU_ADU_MAX - (*ctx->used)) {
        discard(ctx);
        COUNT(ctx, frame_errors);
        result.status = EMBMODBUS_FRAME_ERROR;
        return result;
    }
    memcpy(ctx->rx + (*ctx->used), data, n);
    (*ctx->used) += n;
    (*ctx->state) = EMBMODBUS_STATE_RX;
    return result;
}

/* Validate a completed ADU without interpreting role-specific addresses or PDU. */
static embmodbus_status_t finish_frame(const embmodbus_rtu_rx_t *ctx)
{
    COUNT(ctx, received_frames);
    embmodbus_status_t status = EMBMODBUS_OK;
    if ((*ctx->used) < 4u) {
        COUNT(ctx, frame_errors);
        status = EMBMODBUS_FRAME_ERROR;
    } else if (embmodbus_crc_update(EMBMODBUS_CRC_INIT, ctx->rx, (*ctx->used)) != 0u) {
        COUNT(ctx, crc_errors);
        status = EMBMODBUS_CRC_ERROR;
    }
    if (status == EMBMODBUS_OK) {
        (*ctx->state) = EMBMODBUS_STATE_PENDING;
    } else {
        (*ctx->used) = 0u;
        (*ctx->state) = EMBMODBUS_STATE_IDLE;
    }
    return status;
}

/* Interpret wire events in order; an RX fault may invalidate a pending request. */
embmodbus_status_t embmodbus_rtu_handle_event(const embmodbus_rtu_rx_t *ctx,
    embmodbus_rtu_event_t event)
{
    if (event == EMBMODBUS_RTU_RX_FAULT) {
        COUNT(ctx, rx_faults);
        discard(ctx);
        return EMBMODBUS_FRAME_ERROR;
    }
    if ((*ctx->state) == EMBMODBUS_STATE_PENDING) {
        return EMBMODBUS_WAIT;
    }
    if (event == EMBMODBUS_RTU_GAP_15) {
        if ((*ctx->state) == EMBMODBUS_STATE_RX) {
            (*ctx->state) = EMBMODBUS_STATE_RTU_GAP;
        }
        return EMBMODBUS_OK;
    }
    if ((*ctx->state) == EMBMODBUS_STATE_RX || (*ctx->state) == EMBMODBUS_STATE_RTU_GAP) {
        return finish_frame(ctx);
    }
    (*ctx->used) = 0u;
    (*ctx->state) = EMBMODBUS_STATE_IDLE;
    return EMBMODBUS_OK;
}

/* Seal a caller-reserved ADU containing its PDU at offset one. */
void embmodbus_rtu_seal(uint8_t *adu, size_t pdu_length, uint8_t unit_id)
{
    adu[0] = unit_id;
    const size_t n = pdu_length + 1u;
    const uint16_t crc = embmodbus_crc_update(EMBMODBUS_CRC_INIT, adu, n);
    adu[n] = (uint8_t)crc;
    adu[n + 1u] = (uint8_t)(crc >> 8u);
}

/* =========================================================================
 * API 08: embmodbus_rtu_timing
 * ========================================================================= */
embmodbus_status_t embmodbus_rtu_timing(uint32_t baud, uint8_t bits_per_char,
    embmodbus_rtu_timing_t *out)
{
    if (out == NULL || baud == 0u || (bits_per_char != 10u && bits_per_char != 11u)) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    if (baud > UINT32_C(19200)) {
        *out = (embmodbus_rtu_timing_t){750u, 1750u};
        return EMBMODBUS_OK;
    }
    const uint32_t a = (uint32_t)bits_per_char * UINT32_C(1500000);
    const uint32_t b = (uint32_t)bits_per_char * UINT32_C(3500000);
    out->t15_us = a / baud + (uint32_t)(a % baud != 0u);
    out->t35_us = b / baud + (uint32_t)(b % baud != 0u);
    return EMBMODBUS_OK;
}
#endif
