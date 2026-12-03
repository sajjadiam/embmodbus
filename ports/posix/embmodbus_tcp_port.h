/** @file embmodbus_tcp_port.h
 * @brief Optional Linux TCP connection adapter. Single serialized owner.
 */
#ifndef EMBMODBUS_TCP_PORT_H
#define EMBMODBUS_TCP_PORT_H
#include "embmodbus.h"
#if EMBMODBUS_CFG_ENABLE_TCP
/** @brief Caller-owned connection state; do not copy while attached. */
typedef struct {
    embmodbus_t server;
    int fd;
    uint8_t rx_chunk[64];
    size_t rx_offset;
    size_t rx_length;
    uint8_t *tx;
    size_t tx_capacity;
    size_t tx_offset;
    size_t tx_length;
    bool reserved;
} embmodbus_tcp_port_t;
/** @brief Attach an already connected, exclusively owned TCP socket.
 * On success takes ownership of fd; on failure caller retains fd (flags may
 * have changed). Inactive storage only. cfg must select MBAP; its transport
 * is replaced. RX/TX storage must be non-overlapping and outlive attachment.
 */
embmodbus_status_t embmodbus_tcp_attach(embmodbus_tcp_port_t *port, int fd,
    const embmodbus_config_t *cfg, const embmodbus_tx_t *storage);
/** @brief At most one recv, one send, and one core service; no waiting.
 * On terminal failure closes connection. OK may mean idle or progress.
 */
embmodbus_status_t embmodbus_tcp_service(embmodbus_tcp_port_t *port, uint32_t now_us);
/** @brief Close an attached connection and fence its buffers; idempotent.
 * Requires initialized port (including after a successful attach).
 */
void embmodbus_tcp_close(embmodbus_tcp_port_t *port);
#endif
#endif
