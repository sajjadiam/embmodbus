/** @file embmodbus_pdu.c
 * @brief Server PDU validation, execution and register byte views.
 */
#include "embmodbus_internal.h"
#include <string.h>

#define EX_FUNCTION 0x01u
#define EX_ADDRESS  0x02u
#define EX_VALUE    0x03u
#define EX_FAILURE  0x04u
#define PDU_READ_ENABLED (EMBMODBUS_CFG_ENABLE_FC03 || EMBMODBUS_CFG_ENABLE_FC04)
#define PDU_WRITE_ENABLED (EMBMODBUS_CFG_ENABLE_FC06 || EMBMODBUS_CFG_ENABLE_FC16)


#if PDU_READ_ENABLED || PDU_WRITE_ENABLED
/* Check the configured FC set without retaining disabled handlers. */
static bool function_enabled(uint8_t fc)
{
    switch (fc) {
#if EMBMODBUS_CFG_ENABLE_FC03
    case 0x03u: return true;
#endif
#if EMBMODBUS_CFG_ENABLE_FC04
    case 0x04u: return true;
#endif
#if EMBMODBUS_CFG_ENABLE_FC06
    case 0x06u: return true;
#endif
#if EMBMODBUS_CFG_ENABLE_FC16
    case 0x10u: return true;
#endif
    default: return false;
    }
}

/* Identify read function codes, independent of transport. */
static bool is_read(uint8_t fc)
{
    return fc == 0x03u || fc == 0x04u;
}

/* Decode validated shapes; check quantity and byte count before address. */
static uint8_t decode_request(const uint8_t *pdu, size_t length,
    embmodbus_pdu_plan_t *plan)
{
    embmodbus_request_t *r = &plan->request;
    const bool multiple = r->function == 0x10u;
    if ((!multiple && length != 5u) || (multiple && length < 6u)) {
        return EX_VALUE;
    }
    r->address = embmodbus_be16_get(pdu + 1u);
    r->quantity = r->function == 0x06u ? 1u : embmodbus_be16_get(pdu + 3u);
    const uint16_t maximum = is_read(r->function) ? EMBMODBUS_READ_MAX : EMBMODBUS_WRITE_MAX;
    if (r->quantity == 0u || r->quantity > maximum) {
        return EX_VALUE;
    }
    if (multiple) {
        const size_t count = (size_t)r->quantity * 2u;
        if ((size_t)pdu[5] != count || length != 6u + count) {
            return EX_VALUE;
        }
    }
    if ((uint32_t)r->address + (uint32_t)r->quantity > UINT32_C(65536)) {
        return EX_ADDRESS;
    }
    r->table = r->function == 0x04u ? EMBMODBUS_INPUT : EMBMODBUS_HOLDING;
    if (!is_read(r->function)) {
        plan->values = pdu + (multiple ? 6u : 3u);
    }
    return 0u;
}

#endif

/* =========================================================================
 * Internal API 01: embmodbus_pdu_prepare
 * ========================================================================= */
embmodbus_status_t embmodbus_pdu_prepare(const uint8_t *pdu, size_t length,
    const embmodbus_request_t *meta, embmodbus_pdu_plan_t *plan)
{
    if (pdu == NULL || meta == NULL || plan == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    if (length == 0u || length > EMBMODBUS_PDU_MAX || pdu[0] == 0u || pdu[0] >= 0x80u) {
        return EMBMODBUS_FRAME_ERROR;
    }
    if ((meta->mode != EMBMODBUS_RTU && meta->mode != EMBMODBUS_MBAP) ||
        (meta->mode == EMBMODBUS_RTU && (meta->unit_id > 247u ||
            meta->broadcast != (meta->unit_id == 0u))) ||
        (meta->mode == EMBMODBUS_MBAP && meta->broadcast)) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    *plan = (embmodbus_pdu_plan_t){0};
    plan->request.mode = meta->mode;
    plan->request.unit_id = meta->unit_id;
    plan->request.transaction_id = meta->mode == EMBMODBUS_MBAP ? meta->transaction_id : 0u;
    plan->request.broadcast = meta->broadcast;
    plan->request.function = pdu[0];
#if PDU_READ_ENABLED || PDU_WRITE_ENABLED
    plan->exception = function_enabled(pdu[0]) ? decode_request(pdu, length, plan) : EX_FUNCTION;
    if (!meta->broadcast) {
        plan->required = plan->exception != 0u ? 2u :
            (is_read(pdu[0]) ? 2u + (size_t)plan->request.quantity * 2u : 5u);
    }
#else
    plan->exception = EX_FUNCTION;
    plan->required = meta->broadcast ? 0u : 2u;
#endif
    return EMBMODBUS_OK;
}

#if PDU_READ_ENABLED || PDU_WRITE_ENABLED
/* Translate application failures; unknown model results fail closed. */
static uint8_t model_exception(embmodbus_model_result_t result)
{
    if (result == EMBMODBUS_MODEL_OK) {
        return 0u;
    }
    return result == EMBMODBUS_MODEL_ILLEGAL_ADDRESS ? EX_ADDRESS : EX_FAILURE;
}


#endif

#if PDU_READ_ENABLED
/* Run a coherent read directly into pre-cleared response storage. */
static uint8_t execute_read(const embmodbus_pdu_plan_t *plan,
    const embmodbus_model_t *model, embmodbus_pdu_response_t *response)
{
    const embmodbus_request_t *r = &plan->request;
    embmodbus_regs_out_t out = {response->data + 2u, r->quantity};
    if (model->read == NULL) {
        return EX_FAILURE;
    }
    memset(out.bytes, 0, (size_t)out.quantity * 2u);
    const uint8_t ex = model_exception(model->read(model->user, r, &out));
    if (ex == 0u) {
        response->data[0] = r->function;
        response->data[1] = (uint8_t)((size_t)r->quantity * 2u);
        response->used = plan->required;
    }
    return ex;
}


#endif

#if PDU_WRITE_ENABLED
/* Execute one atomic application write, then encode the normal echo if needed. */
static uint8_t execute_write(const embmodbus_pdu_plan_t *plan,
    const embmodbus_model_t *model, embmodbus_pdu_response_t *response)
{
    const embmodbus_request_t *r = &plan->request;
    const embmodbus_regs_in_t in = {plan->values, r->quantity};
    if (model->write == NULL) {
        return EX_FAILURE;
    }
    const uint8_t ex = model_exception(model->write(model->user, r, &in));
    if (ex == 0u && !r->broadcast) {
        response->data[0] = r->function;
        embmodbus_be16_put(response->data + 1u, r->address);
        const uint16_t echo = r->function == 0x06u ? embmodbus_be16_get(plan->values) : r->quantity;
        embmodbus_be16_put(response->data + 3u, echo);
        response->used = 5u;
    }
    return ex;
}

#endif

/* =========================================================================
 * Internal API 02: embmodbus_pdu_execute
 * ========================================================================= */
embmodbus_status_t embmodbus_pdu_execute(const embmodbus_pdu_plan_t *plan,
    const embmodbus_model_t *model, embmodbus_pdu_response_t *response)
{
    if (plan == NULL || model == NULL || response == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    response->used = 0u;
    if (!plan->request.broadcast && (response->data == NULL || response->capacity < plan->required)) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    uint8_t ex = plan->exception;
#if PDU_READ_ENABLED || PDU_WRITE_ENABLED
    if (ex == 0u) {
        if (is_read(plan->request.function)) {
#if PDU_READ_ENABLED
            if (!plan->request.broadcast) {
                ex = execute_read(plan, model, response);
            }
#else
            ex = EX_FUNCTION;
#endif
        } else {
#if PDU_WRITE_ENABLED
            ex = execute_write(plan, model, response);
#else
            ex = EX_FUNCTION;
#endif
        }
    }
#endif
    if (ex != 0u && !plan->request.broadcast) {
        response->data[0] = (uint8_t)(plan->request.function | 0x80u);
        response->data[1] = ex;
        response->used = 2u;
    }
    return EMBMODBUS_OK;
}

/* =========================================================================
 * API 06: embmodbus_regs_set
 * ========================================================================= */
bool embmodbus_regs_set(embmodbus_regs_out_t *out, uint16_t index, uint16_t value)
{
    if (out == NULL || out->bytes == NULL || out->quantity > EMBMODBUS_READ_MAX || index >= out->quantity) {
        return false;
    }
    embmodbus_be16_put(out->bytes + (size_t)index * 2u, value);
    return true;
}

/* =========================================================================
 * API 07: embmodbus_regs_get
 * ========================================================================= */
bool embmodbus_regs_get(const embmodbus_regs_in_t *in, uint16_t index, uint16_t *value)
{
    if (in == NULL || in->bytes == NULL || value == NULL || in->quantity > EMBMODBUS_WRITE_MAX || index >= in->quantity) {
        return false;
    }
    *value = embmodbus_be16_get(in->bytes + (size_t)index * 2u);
    return true;
}
