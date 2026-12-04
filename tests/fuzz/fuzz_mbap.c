/** @file fuzz_mbap.c
 * @brief Stream assembly oracle and public-server session boundary checks.
 */
#include "embmodbus_mbap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); \
} } while (0)

static uint16_t get_word(const uint8_t *p)
{
    return (uint16_t)((uint32_t)p[0] * 256u + p[1]);
}

static void put_word(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value / 256u);
    p[1] = (uint8_t)(value % 256u);
}

static void header(uint8_t *p, uint16_t tid, uint8_t unit, size_t length)
{
    put_word(p, tid);
    p[2] = 0u;
    p[3] = 0u;
    put_word(p + 4u, (uint16_t)(length + 1u));
    p[6] = unit;
}

typedef struct {
    uint8_t bytes[260];
    size_t n;
    size_t target;
    uint64_t start;
    bool complete;
    bool faulted;
    uint32_t frames;
    uint32_t errors;
    uint32_t timeouts;
} oracle_t;

typedef struct {
    oracle_t ref;
    uint64_t now;
    uint32_t timeout;
    uint8_t rx[260];
    size_t used;
    size_t expected;
    uint32_t started;
    embmodbus_state_t state;
    embmodbus_diag_t diag;
    embmodbus_mbap_rx_t view;
} fixture_t;

static void verify(const fixture_t *f)
{
    const oracle_t *r = &f->ref;
    const embmodbus_state_t state = r->faulted ? EMBMODBUS_STATE_SESSION_FAULT :
        r->complete ? EMBMODBUS_STATE_PENDING : r->n != 0u ?
        EMBMODBUS_STATE_RX : EMBMODBUS_STATE_IDLE;
    REQUIRE(f->state == state && f->used == r->n && f->expected == r->target);
    REQUIRE(f->started == (uint32_t)r->start && f->used <= sizeof f->rx);
    REQUIRE(memcmp(f->rx, r->bytes, sizeof f->rx) == 0);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    REQUIRE(f->diag.received_frames == r->frames);
    REQUIRE(f->diag.frame_errors == r->errors);
    REQUIRE(f->diag.timeouts == r->timeouts);
#endif
}

static void fail(oracle_t *r)
{
    r->n = 0u;
    r->target = 0u;
    r->complete = false;
    r->faulted = true;
}

/* The model clock never wraps; the device sees only its low 32 bits. */
static embmodbus_status_t deadline(fixture_t *f)
{
    oracle_t *r = &f->ref;
    if (!r->faulted && !r->complete && r->n != 0u &&
        f->now >= r->start + f->timeout) {
        ++r->timeouts;
        fail(r);
        return EMBMODBUS_TIMEOUT;
    }
    return EMBMODBUS_OK;
}

/* Consume one byte at a time in the model, independent of production append. */
static void feed(fixture_t *f, const uint8_t *p, size_t n)
{
    oracle_t *r = &f->ref;
    /* Faulted sessions must be fenced by the owner; never call the private
     * framer outside its documented preconditions. */
    if (r->faulted) { verify(f); return; }
    embmodbus_status_t status = deadline(f);
    size_t consumed = 0u;
    if (status == EMBMODBUS_OK) {
        if (r->complete) {
            status = EMBMODBUS_WAIT;
        } else {
            while (consumed < n) {
                if (r->n == 0u) { r->start = f->now; }
                REQUIRE(r->n < sizeof r->bytes);
                r->bytes[r->n++] = p[consumed++];
                if (r->n == 6u) {
                    const uint16_t length = get_word(r->bytes + 4u);
                    if (r->bytes[2] != 0u || r->bytes[3] != 0u ||
                        length < 2u || length > 254u) {
                        ++r->errors;
                        fail(r);
                        status = EMBMODBUS_FRAME_ERROR;
                        break;
                    }
                    r->target = 6u + (size_t)length;
                }
                if (r->target != 0u && r->n == r->target) {
                    r->complete = true;
                    ++r->frames;
                    break;
                }
            }
        }
    }
    const embmodbus_feed_result_t got = embmodbus_mbap_feed(&f->view, p, n,
        (uint32_t)f->now);
    REQUIRE(got.status == status && got.consumed == consumed);
    verify(f);
}

static void tick(fixture_t *f, uint32_t delta, bool check)
{
    f->now += delta;
    if (check && !f->ref.faulted) {
        const embmodbus_status_t want = deadline(f);
        REQUIRE(embmodbus_mbap_check_time(&f->view, (uint32_t)f->now) == want);
    }
    verify(f);
}

/* Only the neutral framer owner controls retirement/reset of its own storage. */
static void reset(fixture_t *f, bool force)
{
    if (force || f->ref.complete) {
        f->ref.n = 0u;
        f->ref.target = 0u;
        f->ref.complete = false;
        f->ref.faulted = false;
        f->used = 0u;
        f->expected = 0u;
        f->state = EMBMODBUS_STATE_IDLE;
        if (force) {
            f->ref.start = 0u;
            f->started = 0u;
        }
    }
    verify(f);
}

static void framing(const uint8_t *p, size_t n, uint32_t timeout)
{
    fixture_t f = {.now = UINT32_MAX - UINT32_C(2), .timeout = timeout,
        .state = EMBMODBUS_STATE_IDLE};
    memset(f.rx, 0xa5, sizeof f.rx);
    memset(f.ref.bytes, 0xa5, sizeof f.ref.bytes);
    f.view = (embmodbus_mbap_rx_t){.state = &f.state, .used = &f.used,
        .expected = &f.expected, .started_us = &f.started,
        .timeout_us = timeout, .rx = f.rx,
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
        .diag = &f.diag,
#endif
    };
    verify(&f);
    size_t i = 0u;
    for (unsigned step = 0u; i < n && step < 128u; ++step) {
        const unsigned op = p[i++] & 7u;
        if (op == 0u) {
            if (n - i < 2u) { break; }
            const size_t requested = get_word(p + i);
            i += 2u;
            const size_t count = requested < n - i ? requested : n - i;
            feed(&f, p + i, count);
            i += count;
        } else if (op == 1u) {
            if (i == n) { break; }
            const unsigned choice = p[i++] & 3u;
            const uint32_t delta = choice == 0u ? 0u : choice == 1u ?
                timeout - 1u : choice == 2u ? timeout : timeout + 1u;
            tick(&f, delta, true);
        } else if (op == 2u) {
            reset(&f, false);
        } else if (op == 3u || op == 4u) {
            if (n - i < 6u) { break; }
            const size_t len = 1u + (size_t)p[i++] % 253u;
            const size_t cut_control = p[i++];
            const uint8_t flags = p[i++];
            const uint16_t tid = get_word(p + i);
            i += 2u;
            const uint8_t unit = p[i++];
            uint8_t frame[260] = {0};
            const size_t count = len < n - i ? len : n - i;
            memcpy(frame + 7u, p + i, count);
            i += count;
            header(frame, tid, unit, len);
            if (op == 4u) {
                uint8_t sealed[260];
                memset(sealed, 0xa5, sizeof sealed);
                memcpy(sealed + 7u, frame + 7u, len);
                embmodbus_mbap_seal(sealed, len, tid, unit);
                REQUIRE(memcmp(sealed, frame, len + 7u) == 0);
                for (size_t j = len + 7u; j < sizeof sealed; ++j) {
                    REQUIRE(sealed[j] == 0xa5u);
                }
            } else {
                if ((flags & 1u) != 0u) { frame[3] = 1u; }
                if ((flags & 2u) != 0u) { put_word(frame + 4u, 1u); }
                if ((flags & 4u) != 0u) { put_word(frame + 4u, 255u); }
                const size_t cut = cut_control % (len + 8u);
                feed(&f, frame, cut);
                if ((flags & 8u) != 0u) {
                    /* No intervening check: feed itself must detect expiry. */
                    tick(&f, timeout, false);
                }
                feed(&f, frame + cut, len + 7u - cut);
            }
        } else if (op == 5u) {
            feed(&f, NULL, 0u);
        } else if (op == 6u) {
            reset(&f, true);
        } else {
            tick(&f, 1u, true);
        }
    }
    reset(&f, true);
    uint8_t good[8] = {0u};
    header(good, 0x1234u, 255u, 1u);
    good[7] = 0x41u;
    feed(&f, good, sizeof good);
    REQUIRE(f.ref.complete);
    tick(&f, timeout + 1u, true);
    feed(&f, good, sizeof good);
    reset(&f, false);
    feed(&f, good, 1u);
    tick(&f, timeout, true);
    REQUIRE(f.ref.faulted);
    reset(&f, true);
    feed(&f, good, sizeof good);
    REQUIRE(f.ref.complete);
}

typedef struct {
    embmodbus_t server;
    uint8_t rx[260];
    uint8_t tx[12];
    const uint8_t *expected;
    unsigned writes;
    unsigned publishes;
    unsigned reserves;
    bool held;
    bool wait;
} server_t;

static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    server_t *s = user;
    REQUIRE(!s->held && required == sizeof s->tx);
    ++s->reserves;
    if (s->wait) { return EMBMODBUS_WAIT; }
    s->held = true;
    *tx = (embmodbus_tx_t){s->tx, required, s};
    return EMBMODBUS_OK;
}

static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t used)
{
    server_t *s = user;
    REQUIRE(s->held && tx->cookie == s && tx->data == s->tx);
    REQUIRE(used == sizeof s->tx && used <= tx->capacity);
    REQUIRE(memcmp(tx->data, s->expected, used) == 0);
    s->held = false;
    ++s->publishes;
    return EMBMODBUS_OK;
}

static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    (void)user;
    (void)tx;
    REQUIRE(false);
}

static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    server_t *s = user;
    REQUIRE(s->held && !r->broadcast && r->mode == EMBMODBUS_MBAP);
    REQUIRE(r->table == EMBMODBUS_HOLDING && r->function == 6u && r->quantity == 1u);
    REQUIRE(r->unit_id == s->expected[6] && r->transaction_id == get_word(s->expected));
    REQUIRE(r->address == get_word(s->expected + 8u));
    uint16_t value = 0u;
    REQUIRE(embmodbus_regs_get(in, 0u, &value));
    REQUIRE(value == get_word(s->expected + 10u));
    ++s->writes;
    return EMBMODBUS_MODEL_OK;
}

static void public_feed(server_t *s, const uint8_t *p, size_t n, uint32_t now,
    embmodbus_status_t status, size_t consumed)
{
    const embmodbus_feed_result_t r = embmodbus_feed(&s->server, p, n, now);
    REQUIRE(r.status == status && r.consumed == consumed);
}

static void server_scenario(const uint8_t *p, uint32_t timeout)
{
    server_t s = {0};
    const embmodbus_config_t cfg = {.mode = EMBMODBUS_MBAP, .rx = s.rx,
        .rx_capacity = sizeof s.rx, .mbap_timeout_us = timeout,
        .model = {&s, NULL, write_regs}, .transport = {&s, reserve, publish, abort_tx}};
    REQUIRE(embmodbus_init(&s.server, &cfg) == EMBMODBUS_OK);
    uint8_t stream[24] = {0};
    header(stream, get_word(p), p[2], 5u);
    stream[7] = 6u;
    memcpy(stream + 8u, p + 3u, 4u);
    memcpy(stream + 12u, stream, 12u);
    stream[18] ^= 0xffu;
    stream[23] ^= 0xffu;
    /* Deliberately reuse TID: direct server echoes it; it is not a dedup key. */
    const uint32_t now = UINT32_MAX - timeout / 2u;
    const unsigned damage = p[7] % 4u;
    if (damage < 2u) {
        uint8_t bad[24];
        memcpy(bad, stream, sizeof bad);
        if (damage == 0u) { bad[3] = 1u; }
        else { put_word(bad + 4u, 255u); }
        public_feed(&s, bad, sizeof bad, now, EMBMODBUS_FRAME_ERROR, 6u);
    } else {
        public_feed(&s, stream, 1u, now, EMBMODBUS_OK, 1u);
        /* A later byte does not renew the deadline. */
        const uint32_t last = now + timeout - 1u;
        public_feed(&s, stream + 1u, 1u, last, EMBMODBUS_OK, 1u);
        if (damage == 2u) {
            public_feed(&s, stream + 2u, 10u, now + timeout, EMBMODBUS_TIMEOUT, 0u);
        } else {
            REQUIRE(embmodbus_service(&s.server, now + timeout) == EMBMODBUS_TIMEOUT);
        }
    }
    public_feed(&s, stream, sizeof stream, now + timeout, EMBMODBUS_SESSION_LOST, 0u);
    REQUIRE(embmodbus_service(&s.server, now + timeout) == EMBMODBUS_SESSION_LOST);
    REQUIRE(s.writes == 0u && s.reserves == 0u && s.publishes == 0u);
    /* Caller fences old bytes before reset; stream now represents a fresh epoch. */
    REQUIRE(embmodbus_reset(&s.server) == EMBMODBUS_OK);
    const uint32_t fresh = now + timeout;
    const size_t cut = (size_t)p[8] % 12u;
    public_feed(&s, stream, cut, fresh, EMBMODBUS_OK, cut);
    public_feed(&s, stream + cut, sizeof stream - cut, fresh, EMBMODBUS_OK, 12u - cut);
    public_feed(&s, stream + 12u, 12u, fresh, EMBMODBUS_WAIT, 0u);
    s.expected = stream;
    s.wait = true;
    REQUIRE(embmodbus_service(&s.server, fresh + timeout) == EMBMODBUS_WAIT);
    REQUIRE(s.writes == 0u && s.publishes == 0u && s.reserves == 1u);
    s.wait = false;
    REQUIRE(embmodbus_service(&s.server, fresh + timeout) == EMBMODBUS_OK);
    REQUIRE(s.writes == 1u && s.publishes == 1u && s.reserves == 2u);
    REQUIRE(embmodbus_service(&s.server, fresh + timeout) == EMBMODBUS_OK);
    REQUIRE(s.writes == 1u && s.publishes == 1u);
    s.expected = stream + 12u;
    public_feed(&s, stream + 12u, 12u, fresh + timeout, EMBMODBUS_OK, 12u);
    REQUIRE(embmodbus_service(&s.server, fresh + timeout) == EMBMODBUS_OK);
    REQUIRE(s.writes == 2u && s.publishes == 2u && s.reserves == 3u && !s.held);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t diag;
    REQUIRE(embmodbus_get_diag(&s.server, &diag) == EMBMODBUS_OK);
    REQUIRE(diag.received_frames == 2u && diag.valid_requests == 2u);
    REQUIRE(diag.published_responses == 2u && diag.tx_waits == 1u && diag.session_resets == 1u);
    REQUIRE(diag.frame_errors == (uint32_t)(damage < 2u));
    REQUIRE(diag.timeouts == (uint32_t)(damage >= 2u));
#endif
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 10u || size > 1024u) { return 0; }
    const uint32_t timeout = data[9] % 3u == 0u ? 1u :
        data[9] % 3u == 1u ? (uint32_t)data[9] + 1u : (uint32_t)INT32_MAX;
    server_scenario(data, timeout);
    framing(data + 10u, size - 10u, timeout);
    return 0;
}
