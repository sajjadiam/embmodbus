/** @file test_mixed.c
 * @brief Mixed RTU/TCP integration with a serialized shared register model.
 */
#include "embmodbus_rtu_port.h"
#include "embmodbus_tcp_port.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define ROUNDS_MAX 100000u
#define RTU_BUDGET 3u
#define WRITES_ENABLED ((unsigned)EMBMODBUS_CFG_ENABLE_FC16)
#define READS_ENABLED ((unsigned)EMBMODBUS_CFG_ENABLE_FC03)

typedef struct {
    uint16_t words[2];
    unsigned calls[4];
    unsigned writes[4];
    bool active;
} model_t;

typedef struct {
    model_t *model;
    unsigned id;
} binding_t;

typedef struct {
    embmodbus_port_t port;
    uint8_t rx[256], tx[256], snapshot[256];
    uint16_t events[32];
    size_t used;
    unsigned starts;
    bool locked, owned, release;
} rtu_t;

typedef struct {
    embmodbus_tcp_port_t port;
    uint8_t rx[260], tx[260], received[260];
    size_t used;
    int peer;
} tcp_t;

typedef struct {
    model_t model;
    binding_t bindings[4];
    rtu_t rtu[2];
    tcp_t tcp[2];
    uint32_t now;
} fixture_t;

/* Independent wire CRC, not the selected library backend. */
static uint16_t wire_crc(const uint8_t *data, size_t length)
{
    uint16_t crc = UINT16_C(0xffff);
    for (size_t i = 0u; i < length; ++i) {
        crc = (uint16_t)(crc ^ data[i]);
        for (unsigned bit = 0u; bit < 8u; ++bit) {
            const uint16_t poly = (crc & 1u) != 0u ? UINT16_C(0xa001) : 0u;
            crc = (uint16_t)((crc >> 1u) ^ poly);
        }
    }
    return crc;
}

/* Application-owned serialization: both register words are read in one callback. */
static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    binding_t *b = user;
    model_t *m = b->model;
    assert(!m->active && r->address == 0u && r->table == EMBMODBUS_HOLDING);
    assert(r->mode == (b->id < 2u ? EMBMODBUS_RTU : EMBMODBUS_MBAP));
    m->active = true;
    ++m->calls[b->id];
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        assert(embmodbus_regs_set(out, i, m->words[i % 2u]));
    }
    m->active = false;
    return EMBMODBUS_MODEL_OK;
}

/* Validate the whole block in temporary scalar storage before committing it. */
static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    binding_t *b = user;
    model_t *m = b->model;
    uint16_t first, second;
    assert(!m->active && r->address == 0u && r->quantity == 2u && !r->broadcast);
    assert(r->mode == (b->id < 2u ? EMBMODBUS_RTU : EMBMODBUS_MBAP));
    m->active = true;
    ++m->calls[b->id];
    assert(embmodbus_regs_get(in, 0u, &first));
    assert(embmodbus_regs_get(in, 1u, &second));
    assert((uint32_t)first + (uint32_t)second == UINT32_C(65535));
    m->words[0] = first;
    m->words[1] = second;
    ++m->writes[b->id];
    m->active = false;
    return EMBMODBUS_MODEL_OK;
}

/* Fake IRQ save/restore, with ownership checked on every TX claim. */
static uintptr_t lock(void *user)
{
    rtu_t *p = user;
    assert(!p->locked);
    p->locked = true;
    return 1u;
}

/* Verify the fake IRQ state and restore it. */
static void unlock(void *user, uintptr_t key)
{
    rtu_t *p = user;
    assert(p->locked && key == 1u);
    p->locked = false;
}

/* Claim a single board TX slot and save its immutable wire image. */
static bool start(void *user, const uint8_t *data, size_t length)
{
    rtu_t *p = user;
    assert(p->locked && !p->owned && data == p->tx && length <= sizeof p->snapshot);
    assert(wire_crc(data, length) == 0u);
    memcpy(p->snapshot, data, length);
    p->used = length;
    p->owned = true;
    ++p->starts;
    return true;
}

/* Hold TX until the test explicitly releases physical ownership. */
static embmodbus_status_t poll(void *user)
{
    rtu_t *p = user;
    assert(!p->locked && p->owned && memcmp(p->snapshot, p->tx, p->used) == 0);
    if (!p->release) {
        return EMBMODBUS_WAIT;
    }
    p->owned = false;
    return EMBMODBUS_OK;
}

/* Blocking socket establishment is test-only, never part of adapter service. */
static int open_link(tcp_t *p)
{
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    assert(listener >= 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
    assert(bind(listener, (const struct sockaddr *)&addr, (socklen_t)sizeof addr) == 0);
    assert(listen(listener, 1) == 0);
    socklen_t len = (socklen_t)sizeof addr;
    assert(getsockname(listener, (struct sockaddr *)&addr, &len) == 0);
    p->peer = socket(AF_INET, SOCK_STREAM, 0);
    assert(p->peer >= 0 && connect(p->peer, (const struct sockaddr *)&addr, len) == 0);
    const int fd = accept(listener, NULL, NULL);
    assert(fd >= 0 && close(listener) == 0);
    return fd;
}

/* Initialize four independent ports and bind them to one model. */
static void init(fixture_t *f)
{
    *f = (fixture_t){0};
    f->model.words[0] = 0x1111u;
    f->model.words[1] = 0xeeeeu;
    for (unsigned i = 0u; i < 4u; ++i) {
        f->bindings[i] = (binding_t){&f->model, i};
    }
    for (unsigned i = 0u; i < 2u; ++i) {
        rtu_t *r = &f->rtu[i];
        const embmodbus_port_config_t rc = {
            .unit_id = (uint8_t)(i + 1u), .rx = r->rx, .rx_capacity = sizeof r->rx,
            .tx = r->tx, .tx_capacity = sizeof r->tx, .events = r->events,
            .event_capacity = sizeof r->events / sizeof r->events[0],
            .model = {&f->bindings[i], read_regs, write_regs}, .board = r,
            .lock = lock, .unlock = unlock, .tx_start = start, .tx_poll = poll
        };
        assert(embmodbus_port_init(&r->port, &rc) == EMBMODBUS_OK);
        assert(embmodbus_port_rx_event(&r->port, EMBMODBUS_PORT_GAP35));
        tcp_t *t = &f->tcp[i];
        const embmodbus_config_t tc = {.mode = EMBMODBUS_MBAP, .rx = t->rx,
            .rx_capacity = sizeof t->rx, .mbap_timeout_us = 1000000u,
            .model = {&f->bindings[i + 2u], read_regs, write_regs}};
        const embmodbus_tx_t tx = {t->tx, sizeof t->tx, NULL};
        assert(embmodbus_tcp_attach(&t->port, open_link(t), &tc, &tx) == EMBMODBUS_OK);
    }
}

/* Raw wire inputs: append RTU CRC or MBAP header outside the library. */
static void queue_rtu(rtu_t *r, uint8_t unit, const uint8_t *pdu, size_t n)
{
    uint8_t adu[256];
    assert(n <= sizeof adu - 3u);
    adu[0] = unit;
    memcpy(adu + 1u, pdu, n);
    const uint16_t crc = wire_crc(adu, n + 1u);
    adu[n + 1u] = (uint8_t)crc;
    adu[n + 2u] = (uint8_t)(crc >> 8u);
    for (size_t i = 0u; i < n + 3u; ++i) {
        assert(embmodbus_port_rx_event(&r->port, adu[i]));
    }
    assert(embmodbus_port_rx_event(&r->port, EMBMODBUS_PORT_GAP15));
    assert(embmodbus_port_rx_event(&r->port, EMBMODBUS_PORT_GAP35));
}

/* Send one independently encoded MBAP request over loopback. */
static void send_tcp(tcp_t *t, uint8_t unit, const uint8_t *pdu, size_t n)
{
    uint8_t adu[260] = {0x12u, 0x34u, 0u, 0u, 0u, (uint8_t)(n + 1u), unit};
    assert(n <= 253u && t->used == 0u);
    memcpy(adu + 7u, pdu, n);
    assert(send(t->peer, adu, n + 7u, MSG_NOSIGNAL) == (ssize_t)(n + 7u));
}

/* Assert that a service call invokes at most one callback, for its own binding. */
static void check_calls(const model_t *m, const unsigned before[4], unsigned owner)
{
    assert(!m->active);
    for (unsigned i = 0u; i < 4u; ++i) {
        assert(m->calls[i] - before[i] <= (i == owner ? 1u : 0u));
    }
}

/* One bounded round-robin sweep; the scheduler belongs to the test application. */
static void round_step(fixture_t *f)
{
    unsigned before[4];
    for (unsigned i = 0u; i < 2u; ++i) {
        memcpy(before, f->model.calls, sizeof before);
        const size_t queued = f->rtu[i].port.count;
        const bool blocked = f->rtu[i].owned && !f->rtu[i].release;
        const embmodbus_status_t s = embmodbus_port_service(&f->rtu[i].port, f->now, RTU_BUDGET);
        assert(f->rtu[i].port.count <= queued);
        assert(queued - f->rtu[i].port.count <= RTU_BUDGET);
        if (blocked) {
            assert(s == EMBMODBUS_WAIT && f->rtu[i].port.count == queued);
        }
        assert(s == EMBMODBUS_OK || s == EMBMODBUS_WAIT);
        check_calls(&f->model, before, i);
        memcpy(before, f->model.calls, sizeof before);
        tcp_t *t = &f->tcp[i];
        const size_t remaining = t->port.tx_length - t->port.tx_offset;
        const embmodbus_status_t ts = embmodbus_tcp_service(&t->port, f->now);
        if (remaining != 0u) {
            const size_t after = t->port.tx_length - t->port.tx_offset;
            assert(after <= remaining && remaining - after <= 64u);
            assert(f->model.calls[i + 2u] == before[i + 2u]);
        }
        assert(ts == EMBMODBUS_OK || ts == EMBMODBUS_WAIT);
        check_calls(&f->model, before, i + 2u);
        if (t->used < sizeof t->received) {
            const ssize_t n = recv(t->peer, t->received + t->used,
                sizeof t->received - t->used, MSG_DONTWAIT);
            if (n < 0) {
                assert(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
            } else {
                assert(n > 0);
                t->used += (size_t)n;
            }
        }
    }
    ++f->now;
}

/* Pump all ports until the expected complete TCP responses arrive. */
static void wait_responses(fixture_t *f, size_t a, size_t b)
{
    for (unsigned i = 0u; i < ROUNDS_MAX && (f->tcp[0].used < a || f->tcp[1].used < b); ++i) {
        round_step(f);
    }
    assert(f->tcp[0].used == a && f->tcp[1].used == b);
}

/* Compare the complete expected PDU, including disabled-function exceptions. */
static void check_read(const uint8_t *pdu, size_t length, uint16_t quantity, const model_t *m)
{
    if (READS_ENABLED == 0u) {
        assert(length == 2u && pdu[0] == 0x83u && pdu[1] == 1u);
        return;
    }
    assert(length == 2u + (size_t)quantity * 2u && pdu[0] == 3u);
    assert(pdu[1] == (uint8_t)(quantity * 2u));
    for (uint16_t i = 0u; i < quantity; ++i) {
        const uint16_t v = m->words[i % 2u];
        assert(pdu[2u + (size_t)i * 2u] == (uint8_t)(v >> 8u));
        assert(pdu[3u + (size_t)i * 2u] == (uint8_t)v);
    }
}

/* Check transaction and unit identity and the exact MBAP length. */
static void check_mbap(const tcp_t *t, uint8_t unit)
{
    assert(t->used >= 9u && t->received[0] == 0x12u && t->received[1] == 0x34u);
    assert(t->received[2] == 0u && t->received[3] == 0u && t->received[4] == 0u);
    assert((size_t)t->received[5] == t->used - 6u && t->received[6] == unit);
}

/* Stall RTU A; verify independent progress and coherent cross-transport reads. */
static void shared_writes(fixture_t *f)
{
    const uint8_t w1[] = {16u, 0u, 0u, 0u, 2u, 4u, 0x12u, 0x34u, 0xedu, 0xcbu};
    const uint8_t w2[] = {16u, 0u, 0u, 0u, 2u, 4u, 0x56u, 0x78u, 0xa9u, 0x87u};
    const uint8_t read2[] = {3u, 0u, 0u, 0u, 2u};
    queue_rtu(&f->rtu[0], 1u, w1, sizeof w1);
    for (unsigned i = 0u; i < 8u && f->rtu[0].starts == 0u; ++i) round_step(f);
    assert(f->rtu[0].starts == 1u && f->model.writes[0] == WRITES_ENABLED);
    assert(f->model.words[0] == (WRITES_ENABLED ? 0x1234u : 0x1111u));
    assert(f->rtu[0].tx[0] == 1u);
    if (WRITES_ENABLED != 0u) {
        assert(f->rtu[0].used == 8u && memcmp(f->rtu[0].tx + 1u, w1, 5u) == 0);
    } else {
        assert(f->rtu[0].used == 5u && f->rtu[0].tx[1] == 0x90u && f->rtu[0].tx[2] == 1u);
    }
    queue_rtu(&f->rtu[0], 1u, w1, sizeof w1); /* Queued before the recovery fence. */
    send_tcp(&f->tcp[1], 0xffu, read2, sizeof read2);
    wait_responses(f, 0u, READS_ENABLED ? 13u : 9u);
    check_mbap(&f->tcp[1], 0xffu);
    check_read(f->tcp[1].received + 7u, f->tcp[1].used - 7u, 2u, &f->model);
    f->tcp[1].used = 0u;
    send_tcp(&f->tcp[0], 0u, w2, sizeof w2);
    wait_responses(f, WRITES_ENABLED ? 12u : 9u, 0u);
    check_mbap(&f->tcp[0], 0u);
    if (WRITES_ENABLED != 0u) assert(memcmp(f->tcp[0].received + 7u, w2, 5u) == 0);
    else assert(f->tcp[0].received[7] == 0x90u && f->tcp[0].received[8] == 1u);
    assert(f->model.writes[2] == WRITES_ENABLED);
    assert(f->model.words[0] == (WRITES_ENABLED ? 0x5678u : 0x1111u));
    f->tcp[0].used = 0u;
}

/* Long TCP response and RTU/TCP reads progress while RTU A remains stalled. */
static void shared_reads(fixture_t *f)
{
    const uint8_t read2[] = {3u, 0u, 0u, 0u, 2u};
    const uint8_t read125[] = {3u, 0u, 0u, 0u, 125u};
    send_tcp(&f->tcp[0], 0x11u, read125, sizeof read125);
    send_tcp(&f->tcp[1], 0xffu, read2, sizeof read2);
    queue_rtu(&f->rtu[1], 2u, read2, sizeof read2);
    for (unsigned i = 0u; i < 5u; ++i) round_step(f);
    assert(f->rtu[1].starts == 1u && f->rtu[0].owned && f->rtu[0].starts == 1u);
    wait_responses(f, READS_ENABLED ? 259u : 9u, READS_ENABLED ? 13u : 9u);
    check_mbap(&f->tcp[0], 0x11u);
    check_mbap(&f->tcp[1], 0xffu);
    check_read(f->tcp[0].received + 7u, f->tcp[0].used - 7u, 125u, &f->model);
    check_read(f->tcp[1].received + 7u, f->tcp[1].used - 7u, 2u, &f->model);
    assert(f->rtu[1].tx[0] == 2u);
    check_read(f->rtu[1].tx + 1u, f->rtu[1].used - 3u, 2u, &f->model);
    assert(f->model.calls[0] == WRITES_ENABLED && f->model.calls[1] == READS_ENABLED);
    assert(f->model.calls[2] == WRITES_ENABLED + READS_ENABLED);
    assert(f->model.calls[3] == 2u * READS_ENABLED);
}

/* Reset only the stalled instance; other transport state and data remain intact. */
static void finish(fixture_t *f)
{
    assert(embmodbus_port_reset(&f->rtu[0].port) == EMBMODBUS_WAIT);
    f->rtu[0].release = true;
    round_step(f);
    assert(!f->rtu[0].owned && f->rtu[1].owned);
    assert(embmodbus_port_reset(&f->rtu[0].port) == EMBMODBUS_OK);
    assert(f->rtu[0].starts == 1u && f->model.writes[0] == WRITES_ENABLED);
    assert(f->model.words[0] == (WRITES_ENABLED ? 0x5678u : 0x1111u));
    f->rtu[1].release = true;
    round_step(f);
    assert(!f->rtu[1].owned);
    for (unsigned i = 0u; i < 2u; ++i) {
        embmodbus_tcp_close(&f->tcp[i].port);
        assert(close(f->tcp[i].peer) == 0);
    }
}

int main(void)
{
    fixture_t f;
    init(&f);
    shared_writes(&f);
    shared_reads(&f);
    finish(&f);
    puts("Mixed RTU/TCP shared model PASS");
    return 0;
}
