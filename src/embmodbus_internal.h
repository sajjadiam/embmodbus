/** @file embmodbus_internal.h
 * @brief Private protocol contracts; not part of the public ABI.
 */
#ifndef EMBMODBUS_INTERNAL_H
#define EMBMODBUS_INTERNAL_H

#include "embmodbus.h"

#define EMBMODBUS_CRC_INIT UINT16_C(0xFFFF)

/* Read one big-endian word from two accessible bytes. */
static inline uint16_t embmodbus_be16_get(const uint8_t *p)
{
    return (uint16_t)(((uint32_t)p[0] << 8u) | (uint32_t)p[1]);
}

/* Write one big-endian word to two accessible bytes. */
static inline void embmodbus_be16_put(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8u);
    p[1] = (uint8_t)value;
}

#if EMBMODBUS_CFG_ENABLE_RTU
/* Update a CRC over a valid span of at most 256 bytes; NULL only if length=0. */
uint16_t embmodbus_crc_update(uint16_t crc, const uint8_t *data, size_t length);
#endif

/* Server-only plan; borrows immutable request bytes until execution finishes.
 * required is exact worst-case PDU capacity, zero for RTU broadcast.
 * The owner must execute an admitted plan at most once, after TX reservation.
 */
typedef struct {
    embmodbus_request_t request;
    const uint8_t *values;
    uint8_t exception;
    size_t required;
} embmodbus_pdu_plan_t;

typedef struct {
    uint8_t *data;
    size_t capacity;
    size_t used;
} embmodbus_pdu_response_t;

/* meta supplies mode, unit_id, transaction_id and broadcast only. No callbacks.
 * Invalid request FC 0 or response-range FC >= 128 is discarded (local policy).
 * FRAME_ERROR for non-PDU input; otherwise OK with a complete plan.
 */
embmodbus_status_t embmodbus_pdu_prepare(const uint8_t *pdu, size_t length,
    const embmodbus_request_t *meta, embmodbus_pdu_plan_t *plan);

/* Execute a fresh prepared plan once. For unicast, output must not overlap
 * request bytes and must provide required capacity. Broadcast needs no output
 * storage (response object still required). No WAIT or transport operations.
 * Wire exceptions are successful PDU construction, not runtime failures.
 */
embmodbus_status_t embmodbus_pdu_execute(const embmodbus_pdu_plan_t *plan,
    const embmodbus_model_t *model, embmodbus_pdu_response_t *response);

#endif
