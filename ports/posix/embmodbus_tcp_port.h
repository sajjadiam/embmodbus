/** @file embmodbus_tcp_port.h
 * @brief Optional Linux TCP connection adapter. Single serialized owner.
 */
#ifndef EMBMODBUS_TCP_PORT_H
#define EMBMODBUS_TCP_PORT_H
#include "embmodbus.h"
#if EMBMODBUS_CFG_ENABLE_TCP
/** @brief Caller-owned connection state; do not copy while attached. */
typedef struct {
    embmodbus_t server; /**< Embedded portable server context. */
    int fd; /**< Owned connected descriptor; -1 when inactive. */
    uint8_t rx_chunk[64]; /**< Receive staging storage. */
    size_t rx_offset; /**< Consumed prefix of the staged RX chunk. */
    size_t rx_length; /**< Number of staged RX bytes. */
    uint8_t *tx; /**< Caller-owned TX response storage. */
    size_t tx_capacity; /**< TX storage capacity in bytes. */
    size_t tx_offset; /**< Number of response bytes accepted by the socket. */
    size_t tx_length; /**< Total published response length in bytes; zero when empty. */
    bool reserved; /**< Exclusive unpublished TX reservation exists. */
} embmodbus_tcp_port_t;
/** @brief Attach an already connected, exclusively owned TCP socket.
 * On success takes ownership of fd; on failure caller retains fd (flags may
 * have changed). Inactive storage only. cfg must select MBAP; its transport
 * is replaced. RX/TX storage must be non-overlapping and outlive attachment.
 * @param[out] port Inactive caller-owned connection storage.
 * @param[in] fd Connected TCP socket descriptor.
 * @param[in] cfg MBAP server configuration.
 * @param[in] storage Caller-owned TX storage descriptor.
 * @return Attach status; descriptor ownership transfers only on success.
 */
embmodbus_status_t embmodbus_tcp_attach(embmodbus_tcp_port_t *port, int fd,
    const embmodbus_config_t *cfg, const embmodbus_tx_t *storage);
/** @brief At most one 64-byte recv OR one 64-byte send, plus at most one core service.
 * No waiting. Staged input may be consumed without a socket call.
 * On terminal failure closes connection. OK may mean idle or progress.
 * @param[in,out] port Attached connection.
 * @param[in] now_us Owner clock in microseconds, modulo 2^32.
 * @return Connection service status.
 */
embmodbus_status_t embmodbus_tcp_service(embmodbus_tcp_port_t *port, uint32_t now_us);
/** @brief Close an attached connection and fence its buffers; idempotent.
 * Requires initialized port (including after a successful attach).
 * @param[in,out] port Initialized connection storage.
 */
void embmodbus_tcp_close(embmodbus_tcp_port_t *port);
#endif
#endif
