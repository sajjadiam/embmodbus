/** @file embmodbus_tcp_port.c
 * @brief Bounded Linux socket transport; no platform dependency in core.
 */
#include "embmodbus_tcp_port.h"
#if EMBMODBUS_CFG_ENABLE_TCP
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

/* Reserve the sole TX slot before any application side effect. */
static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    embmodbus_tcp_port_t *p = user;
    if (p->fd < 0) {
        return EMBMODBUS_SESSION_LOST;
    }
    if (p->reserved || p->tx_length != 0u) {
        return EMBMODBUS_WAIT;
    }
    if (required > p->tx_capacity) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    p->reserved = true;
    *tx = (embmodbus_tx_t){p->tx, p->tx_capacity, NULL};
    return EMBMODBUS_OK;
}

/* Transfer reservation to the socket sender. */
static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t used)
{
    embmodbus_tcp_port_t *p = user;
    const bool valid = p->reserved && tx->data == p->tx && used != 0u && used <= p->tx_capacity;
    p->reserved = false;
    if (!valid || p->fd < 0) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    p->tx_offset = 0u;
    p->tx_length = used;
    return EMBMODBUS_OK;
}

/* Release an unpublished reservation. */
static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    embmodbus_tcp_port_t *p = user;
    (void)tx;
    p->reserved = false;
}

/* Socket operations interrupted or temporarily unavailable are retryable. */
static bool retryable(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

/* Close only after removing ownership; Linux close must not be retried. */
void embmodbus_tcp_close(embmodbus_tcp_port_t *p)
{
    if (p != NULL && p->fd >= 0) {
        const int fd = p->fd;
        p->fd = -1;
        (void)close(fd);
        p->rx_offset = 0u;
        p->rx_length = 0u;
        p->tx_offset = 0u;
        p->tx_length = 0u;
        p->reserved = false;
        (void)embmodbus_reset(&p->server);
    }
}

/* API 01: attach one established connection. */
embmodbus_status_t embmodbus_tcp_attach(embmodbus_tcp_port_t *p, int fd,
    const embmodbus_config_t *cfg, const embmodbus_tx_t *storage)
{
    if (p == NULL || fd < 0 || cfg == NULL || cfg->mode != EMBMODBUS_MBAP ||
        storage == NULL || storage->data == NULL || storage->capacity < EMBMODBUS_MBAP_ADU_MAX) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    embmodbus_config_t config = *cfg;
    config.transport = (embmodbus_transport_t){p, reserve, publish, abort_tx};
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    /* Disable blocking close (caller exclusively owns the socket). */
    const struct linger linger = {0, 0};
    if (setsockopt(fd, SOL_SOCKET, SO_LINGER, &linger, (socklen_t)sizeof linger) < 0) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    const embmodbus_status_t status = embmodbus_init(&p->server, &config);
    if (status != EMBMODBUS_OK) {
        return status;
    }
    p->fd = fd;
    p->rx_offset = p->rx_length = 0u;
    p->tx_offset = p->tx_length = 0u;
    p->tx = storage->data;
    p->tx_capacity = storage->capacity;
    p->reserved = false;
    return EMBMODBUS_OK;
}

/* Send one bounded chunk; retain unsent bytes and never replay a request. */
static embmodbus_status_t send_chunk(embmodbus_tcp_port_t *p)
{
    const size_t remaining = p->tx_length - p->tx_offset;
    const size_t n = remaining > 64u ? 64u : remaining;
    const ssize_t sent = send(p->fd, p->tx + p->tx_offset, n, MSG_NOSIGNAL);
    if (sent < 0 && retryable()) {
        return EMBMODBUS_WAIT;
    }
    if (sent <= 0) {
        return EMBMODBUS_TRANSPORT_FAULT;
    }
    p->tx_offset += (size_t)sent;
    if (p->tx_offset == p->tx_length) {
        p->tx_offset = p->tx_length = 0u;
    }
    return EMBMODBUS_OK;
}

/* Fill the small staging chunk only after previous input was consumed. */
static embmodbus_status_t receive_chunk(embmodbus_tcp_port_t *p)
{
    if (p->rx_offset != p->rx_length) {
        return EMBMODBUS_OK;
    }
    const ssize_t n = recv(p->fd, p->rx_chunk, sizeof p->rx_chunk, 0);
    if (n < 0 && retryable()) {
        return EMBMODBUS_WAIT;
    }
    if (n <= 0) {
        return n == 0 ? EMBMODBUS_SESSION_LOST : EMBMODBUS_TRANSPORT_FAULT;
    }
    p->rx_offset = 0u;
    p->rx_length = (size_t)n;
    return EMBMODBUS_OK;
}

/* Consume staged bytes and perform at most one application operation. */
static embmodbus_status_t process(embmodbus_tcp_port_t *p, uint32_t now_us)
{
    const embmodbus_status_t rx = receive_chunk(p);
    if (rx != EMBMODBUS_OK && rx != EMBMODBUS_WAIT) {
        return rx;
    }
    if (p->rx_offset != p->rx_length) {
        const embmodbus_feed_result_t feed = embmodbus_feed(&p->server,
            p->rx_chunk + p->rx_offset, p->rx_length - p->rx_offset, now_us);
        p->rx_offset += feed.consumed;
        if (feed.status != EMBMODBUS_OK && feed.status != EMBMODBUS_WAIT) {
            return feed.status;
        }
    }
    return embmodbus_service(&p->server, now_us);
}

/* API 02: one bounded service step. */
embmodbus_status_t embmodbus_tcp_service(embmodbus_tcp_port_t *p, uint32_t now_us)
{
    if (p == NULL) {
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    if (p->fd < 0) {
        return EMBMODBUS_SESSION_LOST;
    }
    const embmodbus_status_t status = p->tx_length != 0u ? send_chunk(p) : process(p, now_us);
    if (status != EMBMODBUS_OK && status != EMBMODBUS_WAIT) {
        embmodbus_tcp_close(p);
    }
    return status;
}
#endif
