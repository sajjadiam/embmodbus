/** @file embmodbus_internal.h
 * @brief Private protocol contracts; not part of the public ABI.
 */
#ifndef EMBMODBUS_INTERNAL_H
#define EMBMODBUS_INTERNAL_H

#include "embmodbus.h"

/** @brief Initial CRC16/MODBUS accumulator value.
 */
#define EMBMODBUS_CRC_INIT UINT16_C(0xFFFF)

/** @brief Decode one big-endian 16-bit word without alignment assumptions.
 * @param[in] p Pointer to two readable bytes.
 * @return Host-order word.
 */
static inline uint16_t embmodbus_be16_get(const uint8_t *p)
{
    return (uint16_t)(((uint32_t)p[0] << 8u) | (uint32_t)p[1]);
}

/** @brief Encode one host-order word in big-endian byte order.
 * @param[out] p Pointer to two writable bytes.
 * @param[in] value Host-order word.
 */
static inline void embmodbus_be16_put(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8u);
    p[1] = (uint8_t)value;
}

#if EMBMODBUS_CFG_ENABLE_RTU
/** @brief Update a CRC16/MODBUS accumulator.
 * @param[in] crc Initial or previously accumulated CRC.
 * @param[in] data Readable input span; NULL only when length is zero.
 * @param[in] length Number of bytes, at most 256 by contract.
 * @return Updated CRC accumulator.
 */
uint16_t embmodbus_crc_update(uint16_t crc, const uint8_t *data, size_t length);
#endif

/** @brief Server-only plan; borrows immutable request bytes until execution finishes.
 * required is exact worst-case PDU capacity, zero for RTU broadcast.
 * The owner must execute an admitted plan at most once, after TX reservation.
 */
typedef struct {
    embmodbus_request_t request; /**< Prepared request metadata. */
    const uint8_t *values; /**< Borrowed request register-value bytes, when applicable. */
    uint8_t exception; /**< Prepared wire exception code; zero for normal execution. */
    size_t required; /**< Required response PDU capacity in bytes. */
} embmodbus_pdu_plan_t;

/** @brief Borrowed response PDU storage and produced length.
 */
typedef struct {
    uint8_t *data; /**< Borrowed payload storage. */
    size_t capacity; /**< Available storage capacity in bytes. */
    size_t used; /**< Number of assembly or response bytes in use. */
} embmodbus_pdu_response_t;

/** @brief Validate request PDU and prepare a server execution plan without callbacks.
 * @param[in] pdu Request bytes borrowed until execution completes.
 * @param[in] length PDU length in bytes.
 * @param[in] meta Framing mode, unit ID, transaction ID and broadcast flag.
 * @param[out] plan Prepared plan on success, including any wire exception.
 * @retval EMBMODBUS_OK Complete plan, possibly containing a wire exception.
 * @retval EMBMODBUS_FRAME_ERROR Invalid PDU length or request function range.
 * @retval EMBMODBUS_INVALID_ARGUMENT Null argument or invalid framing metadata.
 */
embmodbus_status_t embmodbus_pdu_prepare(const uint8_t *pdu, size_t length,
    const embmodbus_request_t *meta, embmodbus_pdu_plan_t *plan);

/** @brief Execute a fresh prepared plan at most once; no transport operations.
 * @param[in] plan Prepared plan with still-valid request bytes.
 * @param[in] model Application callback table.
 * @param[in,out] response Borrowed output storage and produced PDU length.
 * @pre Unicast storage is reserved, non-overlapping and large enough for plan->required.
 * @note Broadcast requires a response object but no output storage.
 * @retval EMBMODBUS_OK Execution completed, including wire exceptions.
 * @retval EMBMODBUS_INVALID_ARGUMENT Null argument or insufficient unicast storage.
 */
embmodbus_status_t embmodbus_pdu_execute(const embmodbus_pdu_plan_t *plan,
    const embmodbus_model_t *model, embmodbus_pdu_response_t *response);

#endif
