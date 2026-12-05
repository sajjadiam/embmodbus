/** @file interop_server.c
 * @brief Test-only loopback TCP and PTY RTU server for external libmodbus.
 */
#define _POSIX_C_SOURCE 200809L
#include "embmodbus_tcp_port.h"
#include "embmodbus_rtu_port.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define REGS 256u
typedef struct {
    uint16_t holding[REGS];
    unsigned writes;
} model_t;

static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    model_t *m = user;
    if ((uint32_t)r->address + r->quantity > REGS)
        return EMBMODBUS_MODEL_ILLEGAL_ADDRESS;
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        const uint16_t addr = (uint16_t)(r->address + i);
        const uint16_t value = r->table == EMBMODBUS_INPUT ?
            (uint16_t)(addr ^ UINT16_C(0xa55a)) : m->holding[addr];
        assert(embmodbus_regs_set(out, i, value));
    }
    return EMBMODBUS_MODEL_OK;
}

static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    model_t *m = user;
    if ((uint32_t)r->address + r->quantity > REGS)
        return EMBMODBUS_MODEL_ILLEGAL_ADDRESS;
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        assert(embmodbus_regs_get(in, i, &m->holding[r->address + i]));
    }
    ++m->writes;
    return EMBMODBUS_MODEL_OK;
}

static uint32_t now_us(void)
{
    struct timespec t;
    assert(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return (uint32_t)((uint64_t)t.tv_sec * UINT64_C(1000000) +
        (uint64_t)t.tv_nsec / UINT64_C(1000));
}

static int tcp_server(void)
{
    model_t m = {0};
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(listener >= 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = 0,
        .sin_addr = {htonl(INADDR_LOOPBACK)}};
    assert(bind(listener, (const struct sockaddr *)&addr, (socklen_t)sizeof addr) == 0);
    assert(listen(listener, 1) == 0);
    socklen_t len = (socklen_t)sizeof addr;
    assert(getsockname(listener, (struct sockaddr *)&addr, &len) == 0);
    printf("READY %u\n", (unsigned)ntohs(addr.sin_port));
    fflush(stdout);
    /* Two independent connections, preserving application map across reconnect. */
    for (unsigned session = 0u; session < 2u; ++session) {
        const int fd = accept(listener, NULL, NULL);
        assert(fd >= 0);
        embmodbus_tcp_port_t port;
        uint8_t rx[260], tx[260];
        const embmodbus_config_t cfg = {.mode = EMBMODBUS_MBAP,
            .rx = rx, .rx_capacity = sizeof rx, .mbap_timeout_us = 1000000u,
            .model = {&m, read_regs, write_regs}};
        const embmodbus_tx_t storage = {tx, sizeof tx, NULL};
        assert(embmodbus_tcp_attach(&port, fd, &cfg, &storage) == EMBMODBUS_OK);
        for (;;) {
            const embmodbus_status_t s = embmodbus_tcp_service(&port, now_us());
            if (s == EMBMODBUS_SESSION_LOST) break;
            assert(s == EMBMODBUS_OK || s == EMBMODBUS_WAIT);
            const struct timespec pause = {0, 100000};
            (void)nanosleep(&pause, NULL);
        }
        embmodbus_tcp_close(&port);
    }
    assert(close(listener) == 0);
    printf("TCP_SERVER_DONE writes=%u\n", m.writes);
    return 0;
}

/* PTY byte stream: synthesize ordered silence after a quiet host interval.
 * This is not UART baud timing or RS485 electrical validation.
 */
typedef struct {
    int fd;
    bool inflight;
} board_t;

static uintptr_t lock_board(void *user)
{
    (void)user;
    return 0u;
}

static void unlock_board(void *user, uintptr_t key)
{
    (void)user;
    assert(key == 0u);
}

static bool start_tx(void *user, const uint8_t *data, size_t length)
{
    board_t *b = user;
    assert(!b->inflight);
    /* Test-only PTY model, with the peer waiting for a bounded ADU. */
    const ssize_t sent = write(b->fd, data, length);
    if (sent != (ssize_t)length) return false;
    b->inflight = true;
    return true;
}

static embmodbus_status_t poll_tx(void *user)
{
    board_t *b = user;
    assert(b->inflight);
    b->inflight = false;
    return EMBMODBUS_OK;
}

static int rtu_server(int fd)
{
    model_t m = {0};
    board_t board = {.fd = fd};
    assert(board.fd >= 0);
    assert(fcntl(board.fd, F_SETFL, O_NONBLOCK) == 0);
    embmodbus_port_t port;
    uint8_t rx[256], tx[256];
    uint16_t events[260];
    const embmodbus_port_config_t cfg = {
        .unit_id = 1u, .rx = rx, .rx_capacity = sizeof rx,
        .tx = tx, .tx_capacity = sizeof tx, .events = events,
        .event_capacity = sizeof events / sizeof events[0],
        .model = {&m, read_regs, write_regs}, .board = &board,
        .lock = lock_board, .unlock = unlock_board,
        .tx_start = start_tx, .tx_poll = poll_tx};
    assert(embmodbus_port_init(&port, &cfg) == EMBMODBUS_OK);
    assert(embmodbus_port_rx_event(&port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&port, now_us(), 260u) == EMBMODBUS_OK);
    puts("READY RTU");
    fflush(stdout);
    bool active = false;
    for (;;) {
        struct pollfd p = {.fd = board.fd, .events = POLLIN};
        const int result = poll(&p, 1, active ? 20 : 100);
        if (result < 0 && errno == EINTR) continue;
        assert(result >= 0);
        if (result > 0) {
            uint8_t chunk[256];
            const ssize_t n = read(board.fd, chunk, sizeof chunk);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n < 0 && errno == EIO) break;
            assert(n >= 0);
            if (n == 0) break;
            for (size_t i = 0u; i < (size_t)n; ++i)
                assert(embmodbus_port_rx_event(&port, chunk[i]));
            active = true;
        } else if (active) {
            assert(embmodbus_port_rx_event(&port, EMBMODBUS_PORT_GAP15));
            assert(embmodbus_port_rx_event(&port, EMBMODBUS_PORT_GAP35));
            active = false;
        }
        const embmodbus_status_t status = embmodbus_port_service(&port, now_us(), 260u);
        assert(status == EMBMODBUS_OK || status == EMBMODBUS_WAIT);
    }
    assert(close(board.fd) == 0);
    printf("RTU_SERVER_DONE writes=%u\n", m.writes);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "tcp") == 0) return tcp_server();
    if (argc == 3 && strcmp(argv[1], "rtu-fd") == 0) return rtu_server(atoi(argv[2]));
    return 2;
}
