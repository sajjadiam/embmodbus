/** @file fuzz_rtu.c
 * @brief Stateful RTU framing oracle and public server recovery scenarios.
 */
#include "embmodbus_rtu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); \
} } while (0)

/* Independent non-reflected polynomial division with explicit bit reversal. */
static uint16_t reverse16(uint16_t x)
{
    uint16_t y = 0u;
    for (unsigned i = 0u; i < 16u; ++i) {
        y = (uint16_t)(((uint32_t)y << 1u) | (x & 1u));
        x = (uint16_t)(x >> 1u);
    }
    return y;
}

static uint16_t crc_ref(const uint8_t *p, size_t n)
{
    uint16_t r = UINT16_C(0xffff);
    for (size_t i = 0u; i < n; ++i) {
        for (unsigned b = 0u; b < 8u; ++b) {
            const bool top = ((((uint32_t)r >> 15u) ^ ((uint32_t)p[i] >> b)) & 1u) != 0u;
            r = (uint16_t)((uint32_t)r << 1u);
            if (top) {
                r = (uint16_t)(r ^ UINT16_C(0x8005));
            }
        }
    }
    return reverse16(r);
}

static void seal_ref(uint8_t *p, size_t n)
{
    const uint16_t crc = crc_ref(p, n - 2u);
    p[n - 2u] = (uint8_t)crc;
    p[n - 1u] = (uint8_t)(crc >> 8u);
}

/* The model uses semantic flags, not the production state enum. */
typedef struct {
    bool synchronized;
    bool gap;
    bool complete;
    size_t n;
    uint8_t bytes[256];
    uint32_t frames;
    uint32_t errors;
    uint32_t crc_errors;
    uint32_t faults;
} reference_t;

typedef struct {
    reference_t ref;
    embmodbus_state_t state;
    size_t used;
    uint8_t rx[256];
    embmodbus_diag_t diag;
    embmodbus_rtu_rx_t view;
} fixture_t;

static void verify(const fixture_t *f)
{
    const reference_t *r = &f->ref;
    const embmodbus_state_t expected = !r->synchronized ? EMBMODBUS_STATE_RTU_DISCARD :
        r->complete ? EMBMODBUS_STATE_PENDING : r->n == 0u ? EMBMODBUS_STATE_IDLE :
        r->gap ? EMBMODBUS_STATE_RTU_GAP : EMBMODBUS_STATE_RX;
    REQUIRE(f->state == expected && f->used == r->n);
    REQUIRE(f->used <= sizeof f->rx);
    REQUIRE(memcmp(f->rx, r->bytes, sizeof f->rx) == 0);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    REQUIRE(f->diag.received_frames == r->frames);
    REQUIRE(f->diag.frame_errors == r->errors);
    REQUIRE(f->diag.crc_errors == r->crc_errors);
    REQUIRE(f->diag.rx_faults == r->faults);
#endif
}

static void clear_frame(reference_t *r, bool synchronized)
{
    r->n = 0u;
    r->gap = false;
    r->complete = false;
    r->synchronized = synchronized;
}

static void feed(fixture_t *f, const uint8_t *p, size_t n)
{
    reference_t *r = &f->ref;
    size_t taken = n < 260u ? n : 260u;
    embmodbus_status_t status = EMBMODBUS_OK;
    if (r->complete) {
        status = EMBMODBUS_WAIT;
        taken = 0u;
    } else if (taken != 0u && r->synchronized) {
        if (r->gap || r->n + taken > 256u) {
            status = EMBMODBUS_FRAME_ERROR;
            ++r->errors;
            clear_frame(r, false);
        } else {
            memcpy(r->bytes + r->n, p, taken);
            r->n += taken;
        }
    }
    const embmodbus_feed_result_t got = embmodbus_rtu_feed(&f->view, p, n);
    REQUIRE(got.status == status && got.consumed == taken);
    verify(f);
}

static void event(fixture_t *f, embmodbus_rtu_event_t e)
{
    reference_t *r = &f->ref;
    embmodbus_status_t status = EMBMODBUS_OK;
    if (e == EMBMODBUS_RTU_RX_FAULT) {
        ++r->faults;
        clear_frame(r, false);
        status = EMBMODBUS_FRAME_ERROR;
    } else if (r->complete) {
        status = EMBMODBUS_WAIT;
    } else if (e == EMBMODBUS_RTU_GAP_15) {
        r->gap = r->n != 0u;
    } else if (r->n == 0u) {
        clear_frame(r, true);
    } else {
        ++r->frames;
        if (r->n < 4u) {
            ++r->errors;
            status = EMBMODBUS_FRAME_ERROR;
        } else {
            const uint16_t expected = crc_ref(r->bytes, r->n - 2u);
            const uint16_t received = (uint16_t)((uint32_t)r->bytes[r->n - 2u] +
                (uint32_t)r->bytes[r->n - 1u] * 256u);
            if (expected != received) {
                ++r->crc_errors;
                status = EMBMODBUS_CRC_ERROR;
            }
        }
        if (status == EMBMODBUS_OK) {
            r->complete = true;
        } else {
            clear_frame(r, true);
        }
    }
    REQUIRE(embmodbus_rtu_handle_event(&f->view, e) == status);
    verify(f);
}

/* Only the neutral framer owner retires an already completed frame. */
static void retire(fixture_t *f)
{
    if (f->ref.complete) {
        clear_frame(&f->ref, true);
        f->state = EMBMODBUS_STATE_IDLE;
        f->used = 0u;
    }
    verify(f);
}

static void framing(const uint8_t *p, size_t n)
{
    fixture_t f = {.state = EMBMODBUS_STATE_RTU_DISCARD};
    memset(f.rx, 0xa5, sizeof f.rx);
    memset(f.ref.bytes, 0xa5, sizeof f.ref.bytes);
    f.view = (embmodbus_rtu_rx_t){.state = &f.state, .used = &f.used, .rx = f.rx,
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
        .diag = &f.diag,
#endif
    };
    verify(&f);
    size_t i = 0u;
    /* At most 128 commands per input, each consuming at least one byte. */
    for (unsigned step = 0u; i < n && step < 128u; ++step) {
        const unsigned op = p[i++] & 7u;
        if (op == 0u) {
            if (n - i < 2u) { break; }
            const size_t requested = (size_t)p[i] * 256u + p[i + 1u];
            i += 2u;
            const size_t count = requested < n - i ? requested : n - i;
            feed(&f, p + i, count);
            i += count;
        } else if (op == 1u) {
            event(&f, EMBMODBUS_RTU_GAP_15);
        } else if (op == 2u) {
            event(&f, EMBMODBUS_RTU_GAP_35);
        } else if (op == 3u) {
            event(&f, EMBMODBUS_RTU_RX_FAULT);
        } else if (op == 4u) {
            retire(&f);
        } else if (op == 5u || op == 7u) {
            if (n - i < 3u) { break; }
            const size_t body = 2u + (size_t)p[i++] % 253u;
            const size_t cut_control = p[i++];
            const uint8_t flags = p[i++];
            uint8_t frame[256] = {0};
            const size_t count = body < n - i ? body : n - i;
            memcpy(frame, p + i, count);
            i += count;
            seal_ref(frame, body + 2u);
            if (op == 7u) {
                uint8_t sealed[256];
                memcpy(sealed, frame, body + 2u);
                embmodbus_rtu_seal(sealed, body - 1u, frame[0]);
                REQUIRE(memcmp(sealed, frame, body + 2u) == 0);
            } else {
                if ((flags & 1u) != 0u) { frame[body] ^= 1u; }
                const size_t cut = cut_control % (body + 3u);
                feed(&f, frame, cut);
                if ((flags & 2u) != 0u) { event(&f, EMBMODBUS_RTU_GAP_15); }
                feed(&f, frame + cut, body + 2u - cut);
                if ((flags & 4u) != 0u) { event(&f, EMBMODBUS_RTU_GAP_35); }
            }
        } else {
            feed(&f, NULL, 0u);
        }
    }
    /* Force a clean epoch and prove a new valid frame can be received. */
    event(&f, EMBMODBUS_RTU_RX_FAULT);
    event(&f, EMBMODBUS_RTU_GAP_35);
    uint8_t good[] = {1u, 6u, 0u, 0u, 0x12u, 0x34u, 0u, 0u};
    seal_ref(good, sizeof good);
    feed(&f, good, sizeof good);
    event(&f, EMBMODBUS_RTU_GAP_35);
    REQUIRE(f.ref.complete);
    feed(&f, good, sizeof good);
    event(&f, EMBMODBUS_RTU_GAP_15);
    retire(&f);
}

typedef struct {
    embmodbus_t server;
    uint8_t rx[256];
    uint8_t tx[256];
    uint8_t request[8];
    unsigned writes;
    unsigned publishes;
    unsigned reserves;
    bool held;
    bool wait;
} server_t;

static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    server_t *s = user;
    REQUIRE(!s->held && required == sizeof s->request);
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
    REQUIRE(used == sizeof s->request && used <= tx->capacity);
    REQUIRE(memcmp(tx->data, s->request, used) == 0 && crc_ref(tx->data, used) == 0u);
    s->held = false;
    ++s->publishes;
    return EMBMODBUS_OK;
}

static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    (void)user;
    (void)tx;
    /* No transport failure is injected in this subphase. */
    REQUIRE(false);
}

static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    server_t *s = user;
    REQUIRE(r->mode == EMBMODBUS_RTU && r->function == 6u && r->quantity == 1u);
    REQUIRE(r->unit_id == s->request[0] && r->broadcast == (r->unit_id == 0u));
    REQUIRE(s->held != r->broadcast && r->address == 0u);
    uint16_t value = 0u;
    REQUIRE(embmodbus_regs_get(in, 0u, &value));
    REQUIRE(value == (uint16_t)((uint32_t)s->request[4] * 256u + s->request[5]));
    ++s->writes;
    return EMBMODBUS_MODEL_OK;
}

static void server_feed(server_t *s, size_t start, size_t count, embmodbus_status_t status)
{
    const embmodbus_feed_result_t r = embmodbus_feed(&s->server, s->request + start, count, 0u);
    REQUIRE(r.status == status && r.consumed == (status == EMBMODBUS_WAIT ? 0u : count));
}

/* Structured public-API scenario: reject a damaged epoch, then admit a fresh one. */
static void server_scenario(const uint8_t *p)
{
    server_t s = {0};
    const embmodbus_config_t cfg = {.mode = EMBMODBUS_RTU, .unit_id = 1u,
        .rx = s.rx, .rx_capacity = sizeof s.rx,
        .model = {&s, NULL, write_regs}, .transport = {&s, reserve, publish, abort_tx}};
    REQUIRE(embmodbus_init(&s.server, &cfg) == EMBMODBUS_OK);
    const unsigned kind = p[0] % 3u;
    s.request[0] = kind == 0u ? 1u : kind == 1u ? 0u : 2u;
    s.request[1] = 6u;
    s.request[4] = p[1];
    s.request[5] = p[2];
    seal_ref(s.request, sizeof s.request);
    /* Initial unsynchronized bytes never execute. */
    server_feed(&s, 0u, 8u, EMBMODBUS_OK);
    REQUIRE(embmodbus_service(&s.server, 0u) == EMBMODBUS_OK);
    REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
    const unsigned damage = p[3] % 3u;
    if (damage == 0u) {
        s.request[6] ^= 1u;
        server_feed(&s, 0u, 8u, EMBMODBUS_OK);
        REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_CRC_ERROR);
        s.request[6] ^= 1u;
    } else if (damage == 1u) {
        server_feed(&s, 0u, 3u, EMBMODBUS_OK);
        REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_15) == EMBMODBUS_OK);
        server_feed(&s, 3u, 5u, EMBMODBUS_FRAME_ERROR);
        REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
    } else {
        server_feed(&s, 0u, 8u, EMBMODBUS_OK);
        REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
        REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_RX_FAULT) == EMBMODBUS_FRAME_ERROR);
        REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
    }
    REQUIRE(embmodbus_service(&s.server, 0u) == EMBMODBUS_OK);
    REQUIRE(s.writes == 0u && s.reserves == 0u && s.publishes == 0u);
    const size_t cut = (size_t)p[4] % 9u;
    server_feed(&s, 0u, cut, EMBMODBUS_OK);
    server_feed(&s, cut, 8u - cut, EMBMODBUS_OK);
    REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_15) == EMBMODBUS_OK);
    REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
    server_feed(&s, 0u, 8u, EMBMODBUS_WAIT);
    REQUIRE(embmodbus_rtu_event(&s.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_WAIT);
    if (kind == 0u) {
        s.wait = true;
        REQUIRE(embmodbus_service(&s.server, 0u) == EMBMODBUS_WAIT);
        REQUIRE(s.writes == 0u && s.publishes == 0u && s.reserves == 1u);
        s.wait = false;
    }
    REQUIRE(embmodbus_service(&s.server, 0u) == EMBMODBUS_OK);
    REQUIRE(s.writes == (kind == 2u ? 0u : 1u));
    REQUIRE(s.publishes == (kind == 0u ? 1u : 0u));
    REQUIRE(s.reserves == (kind == 0u ? 2u : 0u));
    REQUIRE(!s.held);
    REQUIRE(embmodbus_service(&s.server, 0u) == EMBMODBUS_OK);
    REQUIRE(s.writes == (kind == 2u ? 0u : 1u));
    REQUIRE(s.publishes == (kind == 0u ? 1u : 0u));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 5u || size > 1024u) { return 0; }
    server_scenario(data);
    framing(data + 5u, size - 5u);
    return 0;
}
