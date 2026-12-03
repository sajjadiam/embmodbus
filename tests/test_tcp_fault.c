/** @file test_tcp_fault.c
 * @brief Deterministic Linux socket-result injection without production hooks.
 */
#include "embmodbus_tcp_port.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define WRITE_COUNT ((unsigned)EMBMODBUS_CFG_ENABLE_FC06)
#define READ_COUNT ((unsigned)EMBMODBUS_CFG_ENABLE_FC03)
#define WRITE_SIZE (WRITE_COUNT ? 12u : 9u)
#define READ_SIZE (READ_COUNT ? 259u : 9u)

typedef enum { IO_NONE, IO_RX, IO_TX } io_kind_t;
typedef struct {
    embmodbus_tcp_port_t port;
    uint8_t rx[260], tx[260], output[260];
    size_t output_used;
    unsigned writes, reads;
    int peer;
    uint32_t now;
} fixture_t;

typedef struct {
    fixture_t *fixture;
    io_kind_t kind;
    ssize_t result;
    int error;
    const uint8_t *input;
    unsigned calls;
} io_step_t;

/* Single-thread harness only; never linked into the library. */
static io_step_t step;
static const uint8_t write_request[] = {0, 7, 0, 0, 0, 6, 1, 6, 0, 0, 0x12, 0x34};
static const uint8_t read_request[] = {0, 8, 0, 0, 0, 6, 0xff, 3, 0, 0, 0, 125};

/* Script attach failures on a real established descriptor. */
typedef enum { ATTACH_NONE, ATTACH_GETFL, ATTACH_SETFL, ATTACH_LINGER } attach_fault_t;
static attach_fault_t attach_fault;
static int attach_fault_fd = -1;
static unsigned attach_fault_hits;
int __real_fcntl(int fd, int cmd, ...);
int __real_setsockopt(int fd, int level, int name, const void *value, socklen_t length);

int __wrap_fcntl(int fd, int cmd, ...)
{
    if (fd == attach_fault_fd && ((cmd == F_GETFL && attach_fault == ATTACH_GETFL) ||
        (cmd == F_SETFL && attach_fault == ATTACH_SETFL))) {
        ++attach_fault_hits;
        errno = EIO;
        return -1;
    }
    if (cmd == F_SETFL) {
        va_list args;
        va_start(args, cmd);
        const int flags = va_arg(args, int);
        va_end(args);
        return __real_fcntl(fd, cmd, flags);
    }
    /* libgcov locks profile files through the same linker wrapper. */
    if (cmd == F_SETLK || cmd == F_SETLKW || cmd == F_GETLK) {
        va_list args;
        va_start(args, cmd);
        struct flock *const record = va_arg(args, struct flock *);
        va_end(args);
        return __real_fcntl(fd, cmd, record);
    }
    if (cmd != F_GETFL && cmd != F_GETFD) {
        fprintf(stderr, "Unexpected fcntl command %d\n", cmd);
        assert(false);
    }
    return __real_fcntl(fd, cmd);
}

int __wrap_setsockopt(int fd, int level, int name, const void *value, socklen_t length)
{
    if (fd == attach_fault_fd && attach_fault == ATTACH_LINGER &&
        level == SOL_SOCKET && name == SO_LINGER) {
        ++attach_fault_hits;
        errno = EIO;
        return -1;
    }
    return __real_setsockopt(fd, level, name, value, length);
}

/* Fail on unexpected calls, wrong descriptor or an unbounded syscall size. */
static void check_io(int fd, size_t n, io_kind_t kind)
{
    assert(step.fixture != NULL && step.kind == kind && step.calls == 0u);
    assert(fd == step.fixture->port.fd && n > 0u && n <= 64u);
    assert(step.result <= (ssize_t)n);
    ++step.calls;
}

/* GNU ld --wrap: inject exactly one scripted receive result per service. */
ssize_t __wrap_recv(int fd, void *buf, size_t n, int flags)
{
    check_io(fd, n, IO_RX);
    assert(flags == 0 && n == 64u);
    if (step.result > 0) {
        assert(step.input != NULL);
        memcpy(buf, step.input, (size_t)step.result);
    } else if (step.result < 0) {
        errno = step.error;
    }
    return step.result;
}

/* Capture precisely the bytes the simulated kernel accepted. */
ssize_t __wrap_send(int fd, const void *buf, size_t n, int flags)
{
    check_io(fd, n, IO_TX);
    assert(flags == MSG_NOSIGNAL);
    fixture_t *f = step.fixture;
    assert(buf == f->tx + f->port.tx_offset);
    const size_t left = f->port.tx_length - f->port.tx_offset;
    assert(n == (left > 64u ? 64u : left));
    if (step.result > 0) {
        const size_t count = (size_t)step.result;
        assert(count <= sizeof f->output - f->output_used);
        memcpy(f->output + f->output_used, buf, count);
        f->output_used += count;
    } else if (step.result < 0) {
        errno = step.error;
    }
    return step.result;
}

/* One validated application write; its invocation count detects replay. */
static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fixture_t *f = user;
    uint16_t value;
    assert(r->quantity == 1u && !r->broadcast);
    assert(embmodbus_regs_get(in, 0u, &value) && value == 0x1234u);
    ++f->writes;
    return EMBMODBUS_MODEL_OK;
}

/* Encode the maximum FC03 response, independent of transport. */
static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    fixture_t *f = user;
    assert(r->quantity == 125u);
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        assert(embmodbus_regs_set(out, i, 0x4567u));
    }
    ++f->reads;
    return EMBMODBUS_MODEL_OK;
}

/* Real TCP descriptors for attach/close; data syscalls alone are simulated. */
static int connect_peer(fixture_t *f)
{
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(listener >= 0);
    struct sockaddr_in addr = {.sin_family = AF_INET,
        .sin_addr = {htonl(INADDR_LOOPBACK)}};
    assert(bind(listener, (const struct sockaddr *)&addr, (socklen_t)sizeof addr) == 0);
    assert(listen(listener, 1) == 0);
    socklen_t len = (socklen_t)sizeof addr;
    assert(getsockname(listener, (struct sockaddr *)&addr, &len) == 0);
    f->peer = socket(AF_INET, SOCK_STREAM, 0);
    assert(f->peer >= 0 && connect(f->peer, (const struct sockaddr *)&addr, len) == 0);
    int fd = accept(listener, NULL, NULL);
    assert(fd >= 0 && close(listener) == 0);
    return fd;
}

/* Attach an established connection using the existing caller-owned storage. */
static void attach(fixture_t *f, int fd)
{
    const embmodbus_config_t cfg = {.mode = EMBMODBUS_MBAP, .rx = f->rx,
        .rx_capacity = sizeof f->rx, .mbap_timeout_us = 100u,
        .model = {f, read_regs, write_regs}};
    const embmodbus_tx_t tx = {f->tx, sizeof f->tx, NULL};
    assert(embmodbus_tcp_attach(&f->port, fd, &cfg, &tx) == EMBMODBUS_OK);
    assert((fcntl(fd, F_GETFL, 0) & O_NONBLOCK) != 0);
}

/* Initialize a fresh fixture only once; reconnect deliberately does not clear it. */
static void init(fixture_t *f)
{
    *f = (fixture_t){0};
    attach(f, connect_peer(f));
}

/* Run one service call; even error paths must not loop over I/O or callbacks. */
static embmodbus_status_t run(fixture_t *f, io_step_t next)
{
    next.fixture = f;
    step = next;
    const unsigned before = f->reads + f->writes;
    const embmodbus_status_t status = embmodbus_tcp_service(&f->port, f->now++);
    assert(step.calls == (next.kind == IO_NONE ? 0u : 1u));
    assert(f->reads + f->writes - before <= 1u);
    step = (io_step_t){0};
    return status;
}

/* Script a receive fragment (including zero for EOF). */
static embmodbus_status_t rx(fixture_t *f, const uint8_t *data, size_t n)
{
    return run(f, (io_step_t){.kind = IO_RX, .result = (ssize_t)n, .input = data});
}

/* Script a negative syscall return without consuming or producing bytes. */
static embmodbus_status_t io_error(fixture_t *f, io_kind_t kind, int error)
{
    return run(f, (io_step_t){.kind = kind, .result = -1, .error = error});
}

/* Script a positive short send or zero progress. */
static embmodbus_status_t tx(fixture_t *f, size_t n)
{
    return run(f, (io_step_t){.kind = IO_TX, .result = (ssize_t)n});
}

/* Verify terminal errors fence descriptor, staged RX, reservation and TX. */
static void closed(fixture_t *f, int old_fd)
{
    assert(f->port.fd == -1 && f->port.rx_offset == 0u && f->port.rx_length == 0u);
    assert(f->port.tx_offset == 0u && f->port.tx_length == 0u && !f->port.reserved);
    assert(f->port.server.rx_used == 0u && f->port.server.state == EMBMODBUS_STATE_IDLE);
    assert(fcntl(old_fd, F_GETFD) == -1 && errno == EBADF);
    const unsigned before = f->writes + f->reads;
    assert(run(f, (io_step_t){0}) == EMBMODBUS_SESSION_LOST);
    assert(f->writes + f->reads == before);
    embmodbus_tcp_close(&f->port);
    assert(close(f->peer) == 0);
}

/* Fragment header/body and interrupt RX; no write before complete ADU. */
static void receive_fragments(fixture_t *f)
{
    assert(rx(f, write_request, 3u) == EMBMODBUS_OK);
    assert(io_error(f, IO_RX, EAGAIN) == EMBMODBUS_OK);
    assert(f->port.server.rx_used == 3u && f->writes == 0u);
    assert(io_error(f, IO_RX, EINTR) == EMBMODBUS_OK);
    assert(f->port.server.rx_used == 3u && f->writes == 0u);
    assert(rx(f, write_request + 3u, 4u) == EMBMODBUS_OK);
    assert(io_error(f, IO_RX, EWOULDBLOCK) == EMBMODBUS_OK);
    assert(f->port.server.rx_used == 7u && f->writes == 0u);
    assert(rx(f, write_request + 7u, 5u) == EMBMODBUS_OK);
    assert(f->writes == WRITE_COUNT && f->port.tx_length == WRITE_SIZE);
}

/* Check exact wire echo or the disabled-FC exception. */
static void check_write(const fixture_t *f)
{
    const uint8_t exception[] = {0, 7, 0, 0, 0, 3, 1, 0x86, 1};
    const uint8_t *expected = WRITE_COUNT ? write_request : exception;
    assert(f->output_used == WRITE_SIZE && memcmp(f->output, expected, WRITE_SIZE) == 0);
}

/* Short sends and transient errors preserve cursor, buffer and callback count. */
static void retry_send(fixture_t *f)
{
    uint8_t snapshot[260];
    memcpy(snapshot, f->tx, f->port.tx_length);
    assert(tx(f, 2u) == EMBMODBUS_OK);
    for (unsigned i = 0u; i < 3u; ++i) {
        const int errors[] = {EAGAIN, EINTR, EWOULDBLOCK};
        assert(io_error(f, IO_TX, errors[i]) == EMBMODBUS_WAIT);
        assert(f->port.tx_offset == 2u && f->output_used == 2u);
        assert(memcmp(snapshot, f->tx, f->port.tx_length) == 0);
        assert(f->writes == WRITE_COUNT);
    }
    assert(tx(f, 1u) == EMBMODBUS_OK);
    assert(tx(f, WRITE_SIZE - 3u) == EMBMODBUS_OK);
    assert(f->port.tx_length == 0u && f->port.tx_offset == 0u);
    check_write(f);
}

/* Exercise large responses and every bounded send window. */
static void large_read(fixture_t *f)
{
    f->output_used = 0u;
    assert(rx(f, read_request, sizeof read_request) == EMBMODBUS_OK);
    assert(f->reads == READ_COUNT && f->port.tx_length == READ_SIZE);
    while (f->port.tx_length != 0u) {
        const size_t left = f->port.tx_length - f->port.tx_offset;
        assert(tx(f, left > 17u ? 17u : left) == EMBMODBUS_OK);
    }
    const uint8_t prefix[] = {0, 8, 0, 0, 0, 253, 0xff, 3, 250};
    const uint8_t exception[] = {0, 8, 0, 0, 0, 3, 0xff, 0x83, 1};
    assert(f->output_used == READ_SIZE);
    assert(memcmp(f->output, READ_COUNT ? prefix : exception, sizeof prefix) == 0);
    for (size_t i = 9u; i < READ_SIZE; i += 2u) {
        assert(f->output[i] == 0x45u && f->output[i + 1u] == 0x67u);
    }
}

/* A fault before admission never commits a partial request. */
static void receive_loss(int error)
{
    fixture_t f;
    init(&f);
    const int fd = f.port.fd;
    assert(rx(&f, write_request, 7u) == EMBMODBUS_OK);
    const embmodbus_status_t status = error == 0 ? rx(&f, NULL, 0u) :
        io_error(&f, IO_RX, error);
    assert(status == (error == 0 ? EMBMODBUS_SESSION_LOST : EMBMODBUS_TRANSPORT_FAULT));
    assert(f.writes == 0u && f.output_used == 0u);
    closed(&f, fd);
}

/* Fault after commit, with another ADU staged: no replay or second write. */
static void send_loss(int error, bool partial)
{
    fixture_t f;
    init(&f);
    const int fd = f.port.fd;
    uint8_t both[24];
    memcpy(both, write_request, 12u);
    memcpy(both + 12u, write_request, 12u);
    both[13] = 9u;
    assert(rx(&f, both, sizeof both) == EMBMODBUS_OK);
    assert(f.port.rx_offset == 12u && f.port.rx_length == 24u && f.writes == WRITE_COUNT);
    if (partial) {
        assert(tx(&f, 3u) == EMBMODBUS_OK);
        assert(io_error(&f, IO_TX, EINTR) == EMBMODBUS_WAIT);
    }
    const embmodbus_status_t status = error == 0 ? tx(&f, 0u) : io_error(&f, IO_TX, error);
    assert(status == EMBMODBUS_TRANSPORT_FAULT && f.writes == WRITE_COUNT);
    assert(f.output_used == (partial ? 3u : 0u));
    closed(&f, fd);
}

/* Transient RX errors do not extend the assembly deadline. */
static void timeout_on_retry(void)
{
    fixture_t f;
    init(&f);
    const int fd = f.port.fd;
    f.now = UINT32_MAX - 49u;
    assert(rx(&f, write_request, 3u) == EMBMODBUS_OK);
    f.now = 49u;
    assert(io_error(&f, IO_RX, EAGAIN) == EMBMODBUS_OK);
    assert(io_error(&f, IO_RX, EINTR) == EMBMODBUS_TIMEOUT);
    assert(f.writes == 0u);
    closed(&f, fd);
}

/* Reuse the exact descriptor number and dirty context/buffers after close. */
static void reconnect(fixture_t *f, int old_fd)
{
    assert(f->port.fd == -1);
    assert(fcntl(old_fd, F_GETFD) == -1 && errno == EBADF);
    int fd = connect_peer(f);
    if (f->peer == old_fd) {
        f->peer = dup(old_fd);
        assert(f->peer >= 0 && close(old_fd) == 0);
    }
    if (fd != old_fd) {
        assert(fcntl(old_fd, F_GETFD) == -1 && errno == EBADF);
        assert(dup2(fd, old_fd) == old_fd && close(fd) == 0);
        fd = old_fd;
    }
    /* A failed attach must leave the new descriptor owned by the caller. */
    const embmodbus_config_t bad = {.mode = EMBMODBUS_MBAP, .rx = f->rx,
        .rx_capacity = sizeof f->rx, .mbap_timeout_us = 0u};
    const embmodbus_tx_t storage = {f->tx, sizeof f->tx, NULL};
    assert(embmodbus_tcp_attach(&f->port, fd, &bad, &storage) == EMBMODBUS_INVALID_ARGUMENT);
    assert(f->port.fd == -1 && fcntl(fd, F_GETFD) >= 0);
    embmodbus_tcp_close(&f->port);
    assert(fcntl(fd, F_GETFD) >= 0);
    /* No memset of port, rx, tx, or rx_chunk: test logical fencing, not wiping. */
    attach(f, fd);
    f->output_used = 0u;
    assert(f->port.fd == old_fd && f->port.server.rx_used == 0u);
    assert(f->port.server.state == EMBMODBUS_STATE_IDLE);
    assert(f->port.rx_offset == 0u && f->port.rx_length == 0u);
    assert(f->port.tx_offset == 0u && f->port.tx_length == 0u && !f->port.reserved);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t d;
    assert(embmodbus_get_diag(&f->port.server, &d) == EMBMODBUS_OK);
    assert(d.received_frames == 0u && d.valid_requests == 0u &&
        d.published_responses == 0u && d.timeouts == 0u && d.session_resets == 0u);
#endif
    const unsigned before = f->writes + f->reads;
    assert(io_error(f, IO_RX, EAGAIN) == EMBMODBUS_OK);
    assert(f->writes + f->reads == before && f->output_used == 0u);
}

/* A new session may reuse a TID; the old session's bytes must never be replayed. */
static void fresh_request(fixture_t *f, uint8_t unit)
{
    uint8_t req[sizeof write_request];
    memcpy(req, write_request, sizeof req);
    req[6] = unit;
    const unsigned before = f->writes;
    assert(rx(f, req, 4u) == EMBMODBUS_OK && f->writes == before);
    assert(rx(f, req + 4u, sizeof req - 4u) == EMBMODBUS_OK);
    assert(f->writes == before + WRITE_COUNT);
    assert(tx(f, WRITE_SIZE) == EMBMODBUS_OK);
    const uint8_t exception[] = {0, 7, 0, 0, 0, 3, unit, 0x86, 1};
    assert(f->output_used == WRITE_SIZE);
    assert(memcmp(f->output, WRITE_COUNT ? req : exception, WRITE_SIZE) == 0);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t d;
    assert(embmodbus_get_diag(&f->port.server, &d) == EMBMODBUS_OK);
    assert(d.received_frames == 1u && d.published_responses == 1u);
    assert(d.valid_requests == WRITE_COUNT && d.session_resets == 0u);
#endif
}

/* A partial RX, staged RX/partial TX, and explicit close are independent epochs. */
static void session_reuse(void)
{
    fixture_t a, b;
    init(&a);
    init(&b);
    const int fd = a.port.fd;
    assert(rx(&b, write_request, 7u) == EMBMODBUS_OK);
    assert(rx(&a, write_request, 7u) == EMBMODBUS_OK);
    assert(io_error(&a, IO_RX, ECONNRESET) == EMBMODBUS_TRANSPORT_FAULT);
    closed(&a, fd);
    assert(a.writes == 0u && b.writes == 0u && b.port.server.rx_used == 7u);
    reconnect(&a, fd);
    assert(rx(&b, write_request + 7u, 5u) == EMBMODBUS_OK);
    assert(b.writes == WRITE_COUNT && tx(&b, 2u) == EMBMODBUS_OK);
    uint8_t snapshot[260];
    memcpy(snapshot, b.tx, WRITE_SIZE);
    /* A now commits once, leaves another ADU staged and loses the response. */
    uint8_t both[24];
    memcpy(both, write_request, 12u);
    memcpy(both + 12u, write_request, 12u);
    both[13] = 9u;
    assert(rx(&a, both, sizeof both) == EMBMODBUS_OK);
    assert(a.writes == WRITE_COUNT && a.port.rx_offset == 12u && a.port.rx_length == 24u);
    assert(tx(&a, 3u) == EMBMODBUS_OK);
    assert(io_error(&a, IO_TX, EPIPE) == EMBMODBUS_TRANSPORT_FAULT);
    closed(&a, fd);
    reconnect(&a, fd);
    assert(b.port.tx_offset == 2u && b.port.tx_length == WRITE_SIZE);
    assert(memcmp(snapshot, b.tx, WRITE_SIZE) == 0);
    assert(io_error(&b, IO_TX, EAGAIN) == EMBMODBUS_WAIT);
    fresh_request(&a, 0x42u);
    assert(a.writes == 2u * WRITE_COUNT && b.writes == WRITE_COUNT);
    assert(tx(&b, WRITE_SIZE - 2u) == EMBMODBUS_OK);
    check_write(&b);
    /* Explicit close also discards a partial request before storage reuse. */
    assert(rx(&a, write_request, 5u) == EMBMODBUS_OK);
    embmodbus_tcp_close(&a.port);
    closed(&a, fd);
    reconnect(&a, fd);
    fresh_request(&a, 0x99u);
    assert(a.writes == 3u * WRITE_COUNT && b.writes == WRITE_COUNT);
    embmodbus_tcp_close(&a.port);
    embmodbus_tcp_close(&b.port);
    assert(close(a.peer) == 0 && close(b.peer) == 0);
}

/* Argument failures and syscall failures must retain caller fd ownership. */
static void test_attach_guards(void)
{
    fixture_t f = {0};
    const int fd = connect_peer(&f);
    const embmodbus_config_t cfg = {.mode = EMBMODBUS_MBAP, .rx = f.rx,
        .rx_capacity = sizeof f.rx, .mbap_timeout_us = 100u,
        .model = {&f, read_regs, write_regs}};
    const embmodbus_tx_t storage = {f.tx, sizeof f.tx, NULL};
    assert(embmodbus_tcp_attach(NULL, fd, &cfg, &storage) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_tcp_attach(&f.port, -1, &cfg, &storage) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_tcp_attach(&f.port, fd, NULL, &storage) == EMBMODBUS_INVALID_ARGUMENT);
    embmodbus_config_t bad = cfg;
    bad.mode = EMBMODBUS_RTU;
    assert(embmodbus_tcp_attach(&f.port, fd, &bad, &storage) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_tcp_attach(&f.port, fd, &cfg, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    const embmodbus_tx_t absent = {NULL, sizeof f.tx, NULL};
    const embmodbus_tx_t small = {f.tx, sizeof f.tx - 1u, NULL};
    assert(embmodbus_tcp_attach(&f.port, fd, &cfg, &absent) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_tcp_attach(&f.port, fd, &cfg, &small) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_tcp_service(NULL, 0u) == EMBMODBUS_INVALID_ARGUMENT);
    embmodbus_tcp_close(NULL);
    const attach_fault_t faults[] = {ATTACH_GETFL, ATTACH_SETFL, ATTACH_LINGER};
    for (size_t i = 0u; i < sizeof faults / sizeof faults[0]; ++i) {
        attach_fault_hits = 0u;
        attach_fault_fd = fd;
        attach_fault = faults[i];
        assert(embmodbus_tcp_attach(&f.port, fd, &cfg, &storage) == EMBMODBUS_TRANSPORT_FAULT);
        attach_fault = ATTACH_NONE;
        attach_fault_fd = -1;
        assert(attach_fault_hits == 1u && fcntl(fd, F_GETFD, 0) >= 0);
        assert(f.writes == 0u && f.reads == 0u);
    }
    attach(&f, fd);
    const uint8_t bad_header[] = {0u, 1u, 0u, 1u, 0u, 6u};
    assert(rx(&f, bad_header, sizeof bad_header) == EMBMODBUS_FRAME_ERROR);
    assert(f.writes == 0u && f.reads == 0u);
    closed(&f, fd);
}

int main(void)
{
    fixture_t f;
    init(&f);
    receive_fragments(&f);
    retry_send(&f);
    large_read(&f);
    assert(f.writes == WRITE_COUNT);
    embmodbus_tcp_close(&f.port);
    assert(close(f.peer) == 0);
    receive_loss(0);
    receive_loss(ECONNRESET);
    send_loss(EPIPE, false);
    send_loss(ECONNRESET, true);
    send_loss(0, true);
    timeout_on_retry();
    session_reuse();
    test_attach_guards();
    puts("TCP deterministic fault injection PASS");
    return 0;
}
