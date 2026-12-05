/** @file embmodbus_rtu_port.c
 * @brief Reference bounded event queue and single-slot RTU transport.
 */
#include "embmodbus_rtu_port.h"

#if EMBMODBUS_CFG_ENABLE_RTU
/* Advance a caller-sized ring without division or an overflow-prone sum. */
static size_t advance(size_t index, size_t capacity)
{
    return index == capacity - 1u ? 0u : index + 1u;
}

/* Check the queue under the same short critical section as the producer. */
static bool rx_clear(const embmodbus_port_t *port)
{
    return !port->overflow && port->count == 0u;
}

/* Reserve only before a model callback; do not touch the wire yet. */
static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    embmodbus_port_t *port = user;
    if (port->fault || port->reserved || required > port->cfg.tx_capacity) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    if (port->in_flight) {
        return EMBMODBUS_WAIT;
    }
    const uintptr_t key = port->cfg.lock(port->cfg.board);
    const bool clear = rx_clear(port);
    port->cfg.unlock(port->cfg.board, key);
    if (!clear) {
        port->fault = true;
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    port->reserved = true;
    *tx = (embmodbus_tx_t){port->cfg.tx, port->cfg.tx_capacity, port};
    return EMBMODBUS_OK;
}

/* Consume reservation exactly once, fencing late receive activity before start. */
static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t used)
{
    embmodbus_port_t *port = user;
    const bool valid = port->reserved && !port->in_flight && tx->cookie == port &&
        tx->data == port->cfg.tx && used <= port->cfg.tx_capacity && used >= 4u;
    port->reserved = false;
    if (!valid) {
        port->fault = true;
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    const uintptr_t key = port->cfg.lock(port->cfg.board);
    const bool accepted = rx_clear(port) &&
        port->cfg.tx_start(port->cfg.board, tx->data, used);
    port->in_flight = accepted;
    port->cfg.unlock(port->cfg.board, key);
    if (!accepted) {
        port->fault = true;
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    return EMBMODBUS_OK;
}

/* Release an unpublished reservation, without interacting with DMA. */
static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    embmodbus_port_t *port = user;
    if (!port->reserved || tx->cookie != port) {
        port->fault = true;
    }
    port->reserved = false;
}

/* =========================================================================
 * API 01: embmodbus_port_init
 * ========================================================================= */
embmodbus_status_t embmodbus_port_init(embmodbus_port_t *port,
    const embmodbus_port_config_t *cfg)
{
    if (port == NULL || cfg == NULL || cfg->rx == NULL || cfg->tx == NULL ||
        cfg->events == NULL || cfg->event_capacity == 0u ||
        cfg->event_capacity > SIZE_MAX / sizeof(uint16_t) ||
        cfg->rx_capacity < EMBMODBUS_RTU_ADU_MAX ||
        cfg->tx_capacity < EMBMODBUS_RTU_ADU_MAX || cfg->unit_id == 0u ||
        cfg->unit_id > 247u || cfg->lock == NULL || cfg->unlock == NULL ||
        cfg->tx_start == NULL || cfg->tx_poll == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    const embmodbus_port_config_t copy = *cfg;
    *port = (embmodbus_port_t){0};
    port->cfg = copy;
    const embmodbus_config_t core_cfg = {
        .mode = EMBMODBUS_RTU, .unit_id = copy.unit_id, .rx = copy.rx,
        .rx_capacity = copy.rx_capacity, .model = copy.model,
        .transport = {port, reserve, publish, abort_tx}
    };
    const embmodbus_status_t status = embmodbus_init(&port->server, &core_cfg);
    port->initialized = status == EMBMODBUS_OK;
    return status;
}

/* =========================================================================
 * API 02: embmodbus_port_rx_event
 * ========================================================================= */
bool embmodbus_port_rx_event(embmodbus_port_t *port, uint16_t token)
{
    if (port == NULL || !port->initialized || token > EMBMODBUS_PORT_RX_FAULT) {
        return false;
    }
    const uintptr_t key = port->cfg.lock(port->cfg.board);
    const bool accepted = !port->overflow && port->count < port->cfg.event_capacity;
    if (accepted) {
        port->cfg.events[port->head] = token;
        port->head = advance(port->head, port->cfg.event_capacity);
        ++port->count;
    } else {
        port->overflow = true;
    }
    port->cfg.unlock(port->cfg.board, key);
    return accepted;
}

/* Never reuse TX storage until the board explicitly confirms quiescence. */
static embmodbus_status_t poll_tx(embmodbus_port_t *port)
{
    if (!port->in_flight) {
        return EMBMODBUS_OK;
    }
    const embmodbus_status_t status = port->cfg.tx_poll(port->cfg.board);
    if (status == EMBMODBUS_WAIT) {
        return status;
    }
    if (status == EMBMODBUS_OK || status == EMBMODBUS_TRANSPORT_FAULT) {
        port->in_flight = false;
    }
    if (status != EMBMODBUS_OK) {
        port->fault = true;
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    return EMBMODBUS_OK;
}

/* Atomically discard the entire damaged receive epoch, not just its suffix. */
static bool drop_overflow(embmodbus_port_t *port)
{
    const uintptr_t key = port->cfg.lock(port->cfg.board);
    const bool overflow = port->overflow;
    if (overflow) {
        port->head = 0u;
        port->tail = 0u;
        port->count = 0u;
        port->overflow = false;
    }
    port->cfg.unlock(port->cfg.board, key);
    return overflow;
}

/* Pop one token, leaving any overflow for explicit recovery by the owner. */
static bool pop(embmodbus_port_t *port, uint16_t *token)
{
    const uintptr_t key = port->cfg.lock(port->cfg.board);
    const bool available = !port->overflow && port->count != 0u;
    if (available) {
        *token = port->cfg.events[port->tail];
        port->tail = advance(port->tail, port->cfg.event_capacity);
        --port->count;
    }
    port->cfg.unlock(port->cfg.board, key);
    return available;
}

/* Deliver exactly one token in wire order, marking an end-of-frame boundary. */
static embmodbus_status_t deliver(embmodbus_port_t *port, uint16_t token, uint32_t now)
{
    if (token <= UINT8_MAX) {
        const uint8_t byte = (uint8_t)token;
        const embmodbus_feed_result_t result = embmodbus_feed(&port->server, &byte, 1u, now);
        if (result.consumed != 1u) {
            port->fault = true;
            return EMBMODBUS_TRANSPORT_FAULT;
        }
        return result.status;
    }
    embmodbus_rtu_event_t event = EMBMODBUS_RTU_RX_FAULT;
    if (token == EMBMODBUS_PORT_GAP15) {
        event = EMBMODBUS_RTU_GAP_15;
    } else if (token == EMBMODBUS_PORT_GAP35) {
        event = EMBMODBUS_RTU_GAP_35;
    }
    const embmodbus_status_t status = embmodbus_rtu_event(&port->server, event);
    if (status == EMBMODBUS_WAIT) {
        port->fault = true;
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    port->pending = event == EMBMODBUS_RTU_GAP_35 && status == EMBMODBUS_OK;
    return status;
}

/* Recover before admitting work; once admitted later traffic is a new epoch. */
static embmodbus_status_t process_pending(embmodbus_port_t *port, uint32_t now)
{
    if (drop_overflow(port)) {
        port->pending = false;
        return embmodbus_rtu_event(&port->server, EMBMODBUS_RTU_RX_FAULT);
    }
    const embmodbus_status_t status = embmodbus_service(&port->server, now);
    port->pending = status == EMBMODBUS_WAIT;
    if (status == EMBMODBUS_SESSION_LOST || status == EMBMODBUS_TRANSPORT_FAULT) {
        port->fault = true;
    }
    return status;
}

/* =========================================================================
 * API 03: embmodbus_port_service
 * ========================================================================= */
embmodbus_status_t embmodbus_port_service(embmodbus_port_t *port, uint32_t now_us,
    size_t budget)
{
    if (port == NULL || budget == 0u) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    if (!port->initialized) {
        return EMBMODBUS_INVALID_STATE;
    }
    const embmodbus_status_t tx_status = poll_tx(port);
    if (tx_status != EMBMODBUS_OK) {
        return tx_status;
    }
    if (port->fault) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    if (port->reset_pending) {
        return EMBMODBUS_OK; /* TX is quiescent; owner must finish reset. */
    }
    if (port->pending) {
        return process_pending(port, now_us);
    }
    if (drop_overflow(port)) {
        return embmodbus_rtu_event(&port->server, EMBMODBUS_RTU_RX_FAULT);
    }
    for (size_t i = 0u; i < budget; ++i) {
        uint16_t token = EMBMODBUS_PORT_RX_FAULT;
        if (!pop(port, &token)) {
            break;
        }
        const embmodbus_status_t status = deliver(port, token, now_us);
        if (status != EMBMODBUS_OK) {
            return status;
        }
        if (port->pending) {
            return process_pending(port, now_us);
        }
    }
    return EMBMODBUS_OK;
}

/* =========================================================================
 * API 04: embmodbus_port_reset
 * ========================================================================= */
embmodbus_status_t embmodbus_port_reset(embmodbus_port_t *port)
{
    if (port == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    if (!port->initialized || port->reserved) {
        return EMBMODBUS_INVALID_STATE;
    }
    port->reset_pending = true;
    if (port->in_flight) {
        return EMBMODBUS_WAIT;
    }
    const uintptr_t key = port->cfg.lock(port->cfg.board);
    port->head = 0u;
    port->tail = 0u;
    port->count = 0u;
    port->overflow = false;
    port->cfg.unlock(port->cfg.board, key);
    port->pending = false;
    const embmodbus_status_t status = embmodbus_reset(&port->server);
    if (status == EMBMODBUS_OK) {
        port->fault = false;
        port->reset_pending = false;
    }
    return status;
}
#endif
