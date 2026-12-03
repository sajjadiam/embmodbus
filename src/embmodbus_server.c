/** @file embmodbus_server.c
 * @brief Serialized server lifecycle and transport-neutral request admission.
 */
#include "embmodbus_rtu.h"
#include "embmodbus_mbap.h"

#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
#define COUNT(ctx, field) (++(ctx)->diag.field)
#else
#define COUNT(ctx, field) ((void)(ctx))
#endif

/* Check initialized storage; caller must never pass indeterminate context. */
static embmodbus_status_t check(const embmodbus_t *ctx)
{
    if (ctx == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    if (ctx->state == EMBMODBUS_STATE_UNINITIALIZED) {
        return EMBMODBUS_INVALID_STATE;
    }
    return ctx->state == EMBMODBUS_STATE_SESSION_FAULT ? EMBMODBUS_SESSION_LOST : EMBMODBUS_OK;
}

#if EMBMODBUS_CFG_ENABLE_RTU
/* Borrow only neutral framing state, allowing reuse by a future Client. */
static embmodbus_rtu_rx_t rtu_view(embmodbus_t *ctx)
{
    const embmodbus_rtu_rx_t view = {
        .state = &ctx->state, .used = &ctx->rx_used, .rx = ctx->cfg.rx,
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
        .diag = &ctx->diag,
#endif
    };
    return view;
}
#endif

#if EMBMODBUS_CFG_ENABLE_MBAP
/* Borrow neutral MBAP assembly state. */
static embmodbus_mbap_rx_t mbap_view(embmodbus_t *ctx)
{
    const embmodbus_mbap_rx_t view = {
        .state = &ctx->state, .used = &ctx->rx_used, .rx = ctx->cfg.rx,
        .expected = &ctx->mbap_expected, .started_us = &ctx->mbap_started_us,
        .timeout_us = ctx->cfg.mbap_timeout_us,
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
        .diag = &ctx->diag,
#endif
    };
    return view;
}
#endif

/* =========================================================================
 * API 01: embmodbus_init
 * ========================================================================= */
embmodbus_status_t embmodbus_init(embmodbus_t *ctx, const embmodbus_config_t *cfg)
{
    if (ctx == NULL || cfg == NULL || cfg->rx == NULL || cfg->transport.reserve == NULL ||
        cfg->transport.publish == NULL || cfg->transport.abort == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
#if EMBMODBUS_CFG_ENABLE_RTU
    if (cfg->mode == EMBMODBUS_RTU) {
        if (cfg->unit_id == 0u || cfg->unit_id > 247u || cfg->rx_capacity < EMBMODBUS_RTU_ADU_MAX) {
            return EMBMODBUS_INVALID_ARGUMENT;
        }
        const embmodbus_config_t copy = *cfg;
        *ctx = (embmodbus_t){0};
        ctx->cfg = copy;
        ctx->state = EMBMODBUS_STATE_RTU_DISCARD;
        return EMBMODBUS_OK;
    }
#endif
#if EMBMODBUS_CFG_ENABLE_MBAP
    if (cfg->mode == EMBMODBUS_MBAP && cfg->rx_capacity >= EMBMODBUS_MBAP_ADU_MAX &&
        cfg->mbap_timeout_us != 0u && cfg->mbap_timeout_us <= (uint32_t)INT32_MAX) {
        const embmodbus_config_t copy = *cfg;
        *ctx = (embmodbus_t){0};
        ctx->cfg = copy;
        ctx->state = EMBMODBUS_STATE_IDLE;
        return EMBMODBUS_OK;
    }
#endif
    return EMBMODBUS_INVALID_ARGUMENT;
}

/* =========================================================================
 * API 02: embmodbus_feed
 * ========================================================================= */
embmodbus_feed_result_t embmodbus_feed(embmodbus_t *ctx, const uint8_t *data,
    size_t length, uint32_t now_us)
{
    (void)now_us;
    const embmodbus_status_t status = check(ctx);
    if (status != EMBMODBUS_OK) {
        return (embmodbus_feed_result_t){status, 0u};
    }
    if (data == NULL && length != 0u) {
        return (embmodbus_feed_result_t){EMBMODBUS_INVALID_ARGUMENT, 0u};
    }
#if EMBMODBUS_CFG_ENABLE_RTU
    if (ctx->cfg.mode == EMBMODBUS_RTU) {
        const embmodbus_rtu_rx_t view = rtu_view(ctx);
        return embmodbus_rtu_feed(&view, data, length);
    }
#endif
#if EMBMODBUS_CFG_ENABLE_MBAP
    if (ctx->cfg.mode == EMBMODBUS_MBAP) {
        const embmodbus_mbap_rx_t view = mbap_view(ctx);
        return embmodbus_mbap_feed(&view, data, length, now_us);
    }
#endif
    return (embmodbus_feed_result_t){EMBMODBUS_INVALID_STATE, 0u};
}

#if EMBMODBUS_CFG_ENABLE_RTU
/* =========================================================================
 * API 03: embmodbus_rtu_event
 * ========================================================================= */
embmodbus_status_t embmodbus_rtu_event(embmodbus_t *ctx, embmodbus_rtu_event_t event)
{
    const embmodbus_status_t status = check(ctx);
    if (status != EMBMODBUS_OK) {
        return status;
    }
    if (ctx->cfg.mode != EMBMODBUS_RTU) {
        return EMBMODBUS_INVALID_STATE;
    }
    if (event != EMBMODBUS_RTU_GAP_15 && event != EMBMODBUS_RTU_GAP_35 &&
        event != EMBMODBUS_RTU_RX_FAULT) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    const embmodbus_rtu_rx_t view = rtu_view(ctx);
    return embmodbus_rtu_handle_event(&view, event);
}

#endif

/* Retire an admitted frame. */
static void retire(embmodbus_t *ctx)
{
    ctx->rx_used = 0u;
    ctx->state = EMBMODBUS_STATE_IDLE;
#if EMBMODBUS_CFG_ENABLE_MBAP
    ctx->mbap_expected = 0u;
#endif
}

/* Latch transport failure without reclaiming published storage. */
static embmodbus_status_t fault(embmodbus_t *ctx, embmodbus_status_t status)
{
    ctx->rx_used = 0u;
    ctx->state = EMBMODBUS_STATE_SESSION_FAULT;
    COUNT(ctx, transport_faults);
    return status == EMBMODBUS_SESSION_LOST ? status : EMBMODBUS_TRANSPORT_FAULT;
}

/* Reserve response capacity before invoking a model callback. */
static embmodbus_status_t execute_unicast(embmodbus_t *ctx,
    const embmodbus_pdu_plan_t *plan)
{
    const embmodbus_transport_t *t = &ctx->cfg.transport;
    const size_t overhead = plan->request.mode == EMBMODBUS_RTU ? 3u : 7u;
    const size_t offset = plan->request.mode == EMBMODBUS_RTU ? 1u : 7u;
    const size_t required = plan->required + overhead;
    embmodbus_tx_t tx = {0};
    embmodbus_status_t status = t->reserve(t->user, required, &tx);
    if (status == EMBMODBUS_WAIT) {
        COUNT(ctx, tx_waits);
        return status;
    }
    if (status != EMBMODBUS_OK) {
        return fault(ctx, status);
    }
    if (tx.data == NULL || tx.capacity < required) {
        t->abort(t->user, &tx);
        return fault(ctx, EMBMODBUS_TRANSPORT_FAULT);
    }
    embmodbus_pdu_response_t response = {tx.data + offset, plan->required, 0u};
    status = embmodbus_pdu_execute(plan, &ctx->cfg.model, &response);
    if (status != EMBMODBUS_OK || response.used < 2u || response.used > plan->required) {
        t->abort(t->user, &tx);
        return fault(ctx, EMBMODBUS_TRANSPORT_FAULT);
    }
    if (plan->exception == 0u) {
        COUNT(ctx, valid_requests);
    }
    if ((response.data[0] & 0x80u) != 0u) {
        COUNT(ctx, exceptions);
    }
#if EMBMODBUS_CFG_ENABLE_RTU
    if (plan->request.mode == EMBMODBUS_RTU) {
        embmodbus_rtu_seal(tx.data, response.used, plan->request.unit_id);
    }
#endif
#if EMBMODBUS_CFG_ENABLE_MBAP
    if (plan->request.mode == EMBMODBUS_MBAP) {
        embmodbus_mbap_seal(tx.data, response.used, plan->request.transaction_id,
            plan->request.unit_id);
    }
#endif
    retire(ctx);
    status = t->publish(t->user, &tx, response.used + overhead);
    if (status != EMBMODBUS_OK) {
        return fault(ctx, status);
    }
    COUNT(ctx, published_responses);
    return EMBMODBUS_OK;
}

#if EMBMODBUS_CFG_ENABLE_RTU
/* Apply server address and broadcast policy above the neutral framer. */
static embmodbus_status_t service_rtu(embmodbus_t *ctx)
{
    const uint8_t unit = ctx->cfg.rx[0];
    if (unit != 0u && unit != ctx->cfg.unit_id) {
        COUNT(ctx, address_mismatches);
        retire(ctx);
        return EMBMODBUS_OK;
    }
    const embmodbus_request_t meta = {.mode = EMBMODBUS_RTU, .unit_id = unit, .broadcast = unit == 0u};
    embmodbus_pdu_plan_t plan;
    const embmodbus_status_t status = embmodbus_pdu_prepare(ctx->cfg.rx + 1u,
        ctx->rx_used - 3u, &meta, &plan);
    if (status != EMBMODBUS_OK) {
        COUNT(ctx, frame_errors);
        retire(ctx);
        return status;
    }
    if (!meta.broadcast) {
        return execute_unicast(ctx, &plan);
    }
    if (plan.exception == 0u && (plan.request.function == 0x06u || plan.request.function == 0x10u)) {
        embmodbus_pdu_response_t response = {0};
        (void)embmodbus_pdu_execute(&plan, &ctx->cfg.model, &response);
        COUNT(ctx, valid_requests);
    }
    retire(ctx);
    return EMBMODBUS_OK;
}
#endif

#if EMBMODBUS_CFG_ENABLE_MBAP
/* Direct TCP/USB server accepts and echoes every Unit ID, never broadcasts. */
static embmodbus_status_t service_mbap(embmodbus_t *ctx)
{
    const embmodbus_request_t meta = {.mode = EMBMODBUS_MBAP,
        .unit_id = ctx->cfg.rx[6], .transaction_id = embmodbus_be16_get(ctx->cfg.rx)};
    embmodbus_pdu_plan_t plan;
    const embmodbus_status_t status = embmodbus_pdu_prepare(ctx->cfg.rx + 7u,
        ctx->rx_used - 7u, &meta, &plan);
    if (status != EMBMODBUS_OK) {
        COUNT(ctx, frame_errors);
        retire(ctx);
        return status;
    }
    return execute_unicast(ctx, &plan);
}
#endif

/* =========================================================================
 * API 04: embmodbus_service
 * ========================================================================= */
embmodbus_status_t embmodbus_service(embmodbus_t *ctx, uint32_t now_us)
{
    (void)now_us;
    const embmodbus_status_t status = check(ctx);
    if (status != EMBMODBUS_OK) {
        return status;
    }
#if EMBMODBUS_CFG_ENABLE_MBAP
    if (ctx->cfg.mode == EMBMODBUS_MBAP) {
        const embmodbus_mbap_rx_t view = mbap_view(ctx);
        const embmodbus_status_t timing = embmodbus_mbap_check_time(&view, now_us);
        if (timing != EMBMODBUS_OK) {
            return timing;
        }
        return ctx->state == EMBMODBUS_STATE_PENDING ? service_mbap(ctx) : EMBMODBUS_OK;
    }
#endif
    if (ctx->state != EMBMODBUS_STATE_PENDING) {
        return EMBMODBUS_OK;
    }
#if EMBMODBUS_CFG_ENABLE_RTU
    if (ctx->cfg.mode == EMBMODBUS_RTU) {
        return service_rtu(ctx);
    }
#endif
    return EMBMODBUS_INVALID_STATE;
}

/* =========================================================================
 * API 05: embmodbus_reset
 * ========================================================================= */
embmodbus_status_t embmodbus_reset(embmodbus_t *ctx)
{
    const embmodbus_status_t status = check(ctx);
    if (status != EMBMODBUS_OK && status != EMBMODBUS_SESSION_LOST) {
        return status;
    }
    ctx->rx_used = 0u;
    ctx->state = ctx->cfg.mode == EMBMODBUS_RTU ? EMBMODBUS_STATE_RTU_DISCARD : EMBMODBUS_STATE_IDLE;
#if EMBMODBUS_CFG_ENABLE_MBAP
    ctx->mbap_expected = 0u;
    ctx->mbap_started_us = 0u;
#endif
    COUNT(ctx, session_resets);
    return EMBMODBUS_OK;
}

#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
/* =========================================================================
 * API 09: embmodbus_get_diag
 * ========================================================================= */
embmodbus_status_t embmodbus_get_diag(const embmodbus_t *ctx, embmodbus_diag_t *out)
{
    if (out == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    const embmodbus_status_t status = check(ctx);
    if (status != EMBMODBUS_OK && status != EMBMODBUS_SESSION_LOST) {
        return status;
    }
    *out = ctx->diag;
    return EMBMODBUS_OK;
}
#endif
