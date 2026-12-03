/** @file test_usb_binding.c
 * @brief Host model of the USB MBAP recovery contract; not a USB driver.
 */
#include "embmodbus.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef enum { CLOSED, ACTIVE, FENCING } session_t;
typedef enum { FREE, RESERVED, READY, IN_FLIGHT } tx_state_t;
typedef struct {
    embmodbus_t core;
    uint8_t rx[260], tx[260], snapshot[260];
    size_t used;
    unsigned writes, publishes;
    uint32_t epoch;
    session_t session;
    tx_state_t state;
    bool fail_publish;
} fixture_t;

static const uint8_t request[] = {0, 7, 0, 0, 0, 6, 0, 6, 0, 0, 0x12, 0x34};
#define WRITES ((unsigned)EMBMODBUS_CFG_ENABLE_FC06)

/* A whole response must fit before application admission. */
static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    fixture_t *f = user;
    assert(required <= sizeof f->tx);
    if (f->session != ACTIVE) return EMBMODBUS_SESSION_LOST;
    if (f->state != FREE) return EMBMODBUS_WAIT;
    f->state = RESERVED;
    *tx = (embmodbus_tx_t){f->tx, sizeof f->tx, f};
    return EMBMODBUS_OK;
}

/* Publication consumes the reservation even if the session has failed. */
static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t used)
{
    fixture_t *f = user;
    assert(f->state == RESERVED && tx->cookie == f && tx->data == f->tx);
    assert(used <= sizeof f->tx);
    ++f->publishes;
    if (f->fail_publish) {
        f->state = FREE;
        f->session = FENCING;
        return EMBMODBUS_SESSION_LOST;
    }
    f->used = used;
    f->state = READY;
    return EMBMODBUS_OK;
}

static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    fixture_t *f = user;
    assert(f->state == RESERVED && tx->cookie == f);
    f->state = FREE;
}

static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fixture_t *f = user;
    uint16_t value;
    assert(f->session == ACTIVE && f->state == RESERVED);
    assert(r->mode == EMBMODBUS_MBAP && !r->broadcast && r->unit_id == 0u);
    assert(r->quantity == 1u && embmodbus_regs_get(in, 0u, &value) && value == 0x1234u);
    ++f->writes;
    return EMBMODBUS_MODEL_OK;
}

static void init(fixture_t *f)
{
    *f = (fixture_t){0};
    const embmodbus_config_t cfg = {.mode = EMBMODBUS_MBAP, .rx = f->rx,
        .rx_capacity = sizeof f->rx, .mbap_timeout_us = 100u,
        .model = {f, NULL, write_regs}, .transport = {f, reserve, publish, abort_tx}};
    assert(embmodbus_init(&f->core, &cfg) == EMBMODBUS_OK);
    f->session = ACTIVE;
    f->epoch = 1u;
}

/* Model a loss latch: no new feed or service, even before TX cancellation. */
static void fence(fixture_t *f)
{
    f->session = FENCING;
    if (f->state == READY) f->state = FREE;
}

static embmodbus_feed_result_t feed(fixture_t *f, uint32_t epoch,
    const uint8_t *data, size_t n, uint32_t now)
{
    if (f->session != ACTIVE || epoch != f->epoch)
        return (embmodbus_feed_result_t){EMBMODBUS_SESSION_LOST, 0u};
    const embmodbus_feed_result_t r = embmodbus_feed(&f->core, data, n, now);
    if (r.status != EMBMODBUS_OK && r.status != EMBMODBUS_WAIT) fence(f);
    return r;
}

static embmodbus_status_t service(fixture_t *f, uint32_t now)
{
    if (f->session != ACTIVE) return EMBMODBUS_SESSION_LOST;
    const embmodbus_status_t s = embmodbus_service(&f->core, now);
    if (s != EMBMODBUS_OK && s != EMBMODBUS_WAIT) fence(f);
    return s;
}

/* Simulate a zero-copy endpoint retaining the whole response. */
static void start(fixture_t *f)
{
    assert(f->session == ACTIVE && f->state == READY);
    memcpy(f->snapshot, f->tx, f->used);
    f->state = IN_FLIGHT;
}

/* Only a genuine completion/quiescence for the owned transfer releases it. */
static void complete(fixture_t *f, uint32_t epoch)
{
    if (epoch != f->epoch) return;
    assert(f->state == IN_FLIGHT);
    assert(memcmp(f->tx, f->snapshot, f->used) == 0);
    f->state = FREE;
}

/* The booleans stand for independently verified stack and peer fences. */
static bool reopen(fixture_t *f, bool stack_drained, bool peer_fenced)
{
    assert(f->session == FENCING);
    if (f->state != FREE || !stack_drained || !peer_fenced) return false;
    assert(embmodbus_reset(&f->core) == EMBMODBUS_OK);
    assert(f->epoch != UINT32_MAX);
    ++f->epoch;
    f->used = 0u;
    f->fail_publish = false;
    f->session = ACTIVE;
    return true;
}

static void expect_echo(const fixture_t *f)
{
    const uint8_t ex[] = {0, 7, 0, 0, 0, 3, 0, 0x86, 1};
    const size_t n = WRITES ? sizeof request : sizeof ex;
    assert(f->used == n && memcmp(f->tx, WRITES ? request : ex, n) == 0);
}

/* USB packet boundaries, including ZLPs, have no MBAP meaning. */
static void fragments(void)
{
    for (size_t split = 0u; split <= sizeof request; ++split) {
        fixture_t f; init(&f);
        assert(feed(&f, f.epoch, request, split, 1u).consumed == split);
        assert(feed(&f, f.epoch, NULL, 0u, 2u).consumed == 0u);
        assert(feed(&f, f.epoch, request + split, sizeof request - split, 3u).consumed == sizeof request - split);
        assert(service(&f, 4u) == EMBMODBUS_OK);
        assert(f.writes == WRITES && f.publishes == 1u);
        expect_echo(&f);
    }
}

/* Coalesced input retains its suffix, and an owned TX prevents a second write. */
static void in_flight_reset(void)
{
    fixture_t f; init(&f);
    uint8_t both[24]; memcpy(both, request, 12u); memcpy(both + 12u, request, 12u);
    const uint32_t old = f.epoch;
    assert(feed(&f, old, both, sizeof both, 1u).consumed == 12u);
    assert(service(&f, 2u) == EMBMODBUS_OK); start(&f);
    assert(feed(&f, old, both + 12u, 12u, 3u).consumed == 12u);
    assert(service(&f, 4u) == EMBMODBUS_WAIT && f.writes == WRITES);
    fence(&f);
    assert(service(&f, 5u) == EMBMODBUS_SESSION_LOST);
    assert(!reopen(&f, true, true));
    complete(&f, old);
    assert(!reopen(&f, false, true) && !reopen(&f, true, false));
    assert(reopen(&f, true, true));
    assert(feed(&f, old, request, sizeof request, 6u).consumed == 0u);
    assert(service(&f, 7u) == EMBMODBUS_OK && f.writes == WRITES);
    assert(feed(&f, f.epoch, request, sizeof request, 8u).consumed == sizeof request);
    assert(service(&f, 9u) == EMBMODBUS_OK); start(&f);
    complete(&f, old); /* Old notification cannot release the new transfer. */
    assert(f.state == IN_FLIGHT && f.writes == 2u * WRITES && f.publishes == 2u);
    complete(&f, f.epoch);
}

/* Partial, ready, malformed, timed-out and post-commit failure epochs. */
static void other_resets(void)
{
    fixture_t f; init(&f);
    assert(feed(&f, f.epoch, request, 5u, 0u).consumed == 5u);
    fence(&f); assert(reopen(&f, true, true));
    assert(service(&f, 1u) == EMBMODBUS_OK && f.writes == 0u);
    assert(feed(&f, f.epoch, request, 12u, 2u).consumed == 12u);
    assert(service(&f, 3u) == EMBMODBUS_OK && f.state == READY);
    fence(&f); assert(reopen(&f, true, true));
    assert(f.state == FREE && f.writes == WRITES);
    const uint8_t bad[] = {0, 7, 0, 1, 0, 6};
    assert(feed(&f, f.epoch, bad, sizeof bad, 4u).status == EMBMODBUS_FRAME_ERROR);
    assert(feed(&f, f.epoch, request, 12u, 5u).consumed == 0u);
    assert(reopen(&f, true, true));
    assert(feed(&f, f.epoch, request, 3u, UINT32_MAX - 49u).consumed == 3u);
    assert(service(&f, 50u) == EMBMODBUS_TIMEOUT);
    assert(reopen(&f, true, true));
    f.fail_publish = true;
    assert(feed(&f, f.epoch, request, 12u, 51u).consumed == 12u);
    assert(service(&f, 52u) == EMBMODBUS_SESSION_LOST && f.writes == 2u * WRITES);
    assert(reopen(&f, true, true));
    assert(service(&f, 53u) == EMBMODBUS_OK && f.writes == 2u * WRITES);
}

int main(void)
{
    fragments(); in_flight_reset(); other_resets();
    puts("USB MBAP binding contract model PASS");
    return 0;
}
