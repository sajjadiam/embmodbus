/** @file test_rtu.c
 * @brief Public server API tests using a deterministic wire-event model.
 */
#include "embmodbus_internal.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

#if EMBMODBUS_CFG_ENABLE_RTU

typedef struct {
    embmodbus_t server;
    uint8_t rx[EMBMODBUS_RTU_ADU_MAX];
    uint8_t tx[EMBMODBUS_RTU_ADU_MAX];
    size_t tx_used;
    size_t required;
    unsigned reads;
    unsigned writes;
    unsigned reserves;
    unsigned publishes;
    unsigned aborts;
    uint16_t value;
    embmodbus_status_t reserve_status;
    embmodbus_status_t publish_status;
    embmodbus_model_result_t model_result;
    bool short_buffer;
    bool null_buffer;
    bool held;
    uint32_t now;
} fixture_t;

/* Fake transport retains the reservation until publish or abort. */
static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    fixture_t *f = user;
    ++f->reserves;
    assert(!f->held);
    if (f->reserve_status != EMBMODBUS_OK) {
        return f->reserve_status;
    }
    f->required = required;
    assert(required <= sizeof f->tx);
    f->held = true;
    *tx = (embmodbus_tx_t){f->null_buffer ? NULL : f->tx, f->short_buffer ? required - 1u : required, f};
    return EMBMODBUS_OK;
}

/* Simulate publication, not hardware completion. */
static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t used)
{
    fixture_t *f = user;
    assert(f->held && tx->cookie == f && tx->data == f->tx && used <= tx->capacity);
    assert(embmodbus_crc_update(EMBMODBUS_CRC_INIT, tx->data, used) == 0u);
    f->held = false;
    ++f->publishes;
    f->tx_used = used;
    return f->publish_status;
}

/* Abort only an unpublished reservation. */
static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    fixture_t *f = user;
    assert(f->held && tx->cookie == f);
    f->held = false;
    ++f->aborts;
}

/* Application returns coherent register values. */
static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    fixture_t *f = user;
    ++f->reads;
    assert(f->held && !r->broadcast && r->mode == EMBMODBUS_RTU);
    assert(r->table == (r->function == 4u ? EMBMODBUS_INPUT : EMBMODBUS_HOLDING));
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        assert(embmodbus_regs_set(out, i, (uint16_t)(f->value + i)));
    }
    return f->model_result;
}

/* Write failure leaves the application value unchanged. */
static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fixture_t *f = user;
    ++f->writes;
    assert(r->broadcast != f->held);
    uint16_t value;
    assert(embmodbus_regs_get(in, 0u, &value));
    if (f->model_result == EMBMODBUS_MODEL_OK) {
        f->value = value;
    }
    return f->model_result;
}

/* Initialize a fresh caller-owned server. */
static void setup(fixture_t *f, uint8_t unit)
{
    memset(f, 0, sizeof *f);
    const embmodbus_config_t cfg = {
        .mode = EMBMODBUS_RTU, .unit_id = unit, .rx = f->rx,
        .rx_capacity = sizeof f->rx,
        .model = {f, read_regs, write_regs},
        .transport = {f, reserve, publish, abort_tx}
    };
    assert(embmodbus_init(&f->server, &cfg) == EMBMODBUS_OK);
    f->value = UINT16_C(0x1234);
    f->now = UINT32_MAX - 100u;
}

/* Generate test frames with CRC; phase 2 independently validates CRC. */
static size_t frame(uint8_t *adu, uint8_t unit, const uint8_t *pdu, size_t n)
{
    adu[0] = unit;
    memcpy(adu + 1u, pdu, n);
    const uint16_t crc = embmodbus_crc_update(EMBMODBUS_CRC_INIT, adu, n + 1u);
    adu[n + 1u] = (uint8_t)crc;
    adu[n + 2u] = (uint8_t)(crc >> 8u);
    return n + 3u;
}

/* Feed complete chunks at fake RX timestamps, with no sleeping. */
static embmodbus_feed_result_t feed(fixture_t *f, const uint8_t *data, size_t n)
{
    f->now += (uint32_t)n * UINT32_C(573);
    return embmodbus_feed(&f->server, data, n, f->now);
}

/* Deliver both silence events according to a 19200 baud fake clock. */
static embmodbus_status_t end_frame(fixture_t *f)
{
    f->now += UINT32_C(860);
    assert(embmodbus_rtu_event(&f->server, EMBMODBUS_RTU_GAP_15) == EMBMODBUS_OK);
    f->now += UINT32_C(1146);
    return embmodbus_rtu_event(&f->server, EMBMODBUS_RTU_GAP_35);
}

/* Establish the required inter-frame idle before feeding a request. */
static void idle(fixture_t *f)
{
    f->now += UINT32_C(2006);
    assert(embmodbus_rtu_event(&f->server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
}

/* Deliver one valid ADU with any split point, including endpoints. */
static void request(fixture_t *f, const uint8_t *adu, size_t n, size_t split)
{
    assert(feed(f, adu, split).consumed == split);
    assert(feed(f, adu + split, n - split).consumed == n - split);
    assert(end_frame(f) == EMBMODBUS_OK);
}

static void test_timing(void)
{
    embmodbus_rtu_timing_t t;
    assert(embmodbus_rtu_timing(0u, 11u, &t) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_rtu_timing(9600u, 9u, &t) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_rtu_timing(9600u, 11u, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_rtu_timing(9600u, 11u, &t) == EMBMODBUS_OK);
    assert(t.t15_us == 1719u && t.t35_us == 4011u);
    assert(embmodbus_rtu_timing(19200u, 11u, &t) == EMBMODBUS_OK);
    assert(t.t15_us == 860u && t.t35_us == 2006u);
    assert(embmodbus_rtu_timing(19201u, 11u, &t) == EMBMODBUS_OK);
    assert(t.t15_us == 750u && t.t35_us == 1750u);
    assert(embmodbus_rtu_timing(9600u, 10u, &t) == EMBMODBUS_OK);
    assert(t.t15_us == 1563u && t.t35_us == 3646u);
    assert(embmodbus_rtu_timing(1u, 11u, &t) == EMBMODBUS_OK);
    assert(t.t15_us == UINT32_C(16500000) && t.t35_us == UINT32_C(38500000));
}

static void test_framing(void)
{
    fixture_t f;
    setup(&f, 1u);
    const uint8_t pdu[] = {3u, 0u, 0u, 0u, 2u};
    uint8_t adu[8];
    const size_t n = frame(adu, 1u, pdu, sizeof pdu);
    assert(feed(&f, adu, n).consumed == n);
    assert(end_frame(&f) == EMBMODBUS_OK);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK && f.reserves == 0u);
    for (size_t split = 0u; split <= n; ++split) {
        request(&f, adu, n, split);
        assert(f.server.state == EMBMODBUS_STATE_PENDING);
        assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC03
        const uint8_t expected[] = {1u, 3u, 4u, 0x12u, 0x34u, 0x12u, 0x35u};
        assert(f.tx_used == 9u && memcmp(f.tx, expected, sizeof expected) == 0);
#else
        assert(f.tx_used == 5u && f.tx[1] == 0x83u && f.tx[2] == 1u);
#endif
    }
    unsigned count = f.publishes;
    assert(feed(&f, adu, 3u).status == EMBMODBUS_OK);
    assert(embmodbus_rtu_event(&f.server, EMBMODBUS_RTU_GAP_15) == EMBMODBUS_OK);
    assert(feed(&f, adu + 3u, n - 3u).status == EMBMODBUS_FRAME_ERROR);
    assert(end_frame(&f) == EMBMODBUS_OK);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK && f.publishes == count);
    adu[7] ^= 1u;
    assert(feed(&f, adu, n).status == EMBMODBUS_OK);
    assert(end_frame(&f) == EMBMODBUS_CRC_ERROR);
    adu[7] ^= 1u;
    assert(feed(&f, adu, 3u).status == EMBMODBUS_OK);
    assert(end_frame(&f) == EMBMODBUS_FRAME_ERROR);
    uint8_t oversized[261] = {0};
    embmodbus_feed_result_t r = feed(&f, oversized, sizeof oversized);
    assert(r.status == EMBMODBUS_FRAME_ERROR && r.consumed == 260u);
    assert(feed(&f, oversized + r.consumed, 1u).consumed == 1u);
    idle(&f);
    request(&f, adu, n, n);
    assert(embmodbus_rtu_event(&f.server, EMBMODBUS_RTU_RX_FAULT) == EMBMODBUS_FRAME_ERROR);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK && f.publishes == count);
    idle(&f);
    request(&f, adu, n, 1u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK && f.publishes == count + 1u);
}

static void test_admission(void)
{
    fixture_t f;
    setup(&f, 1u);
    idle(&f);
    const uint8_t pdu[] = {6u, 0u, 0u, 0xABu, 0xCDu};
    uint8_t adu[8];
    size_t n = frame(adu, 1u, pdu, sizeof pdu);
    request(&f, adu, n, 2u);
    f.reserve_status = EMBMODBUS_WAIT;
    for (unsigned i = 0u; i < 10u; ++i) {
        assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_WAIT);
    }
    assert(f.writes == 0u && f.publishes == 0u);
    assert(feed(&f, adu, n).consumed == 0u);
    assert(embmodbus_rtu_event(&f.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_WAIT);
    f.reserve_status = EMBMODBUS_OK;
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK && f.publishes == 1u);
#if EMBMODBUS_CFG_ENABLE_FC06
    assert(f.writes == 1u && f.value == UINT16_C(0xABCD));
    assert(f.tx_used == n && memcmp(f.tx, adu, n) == 0);
#else
    assert(f.writes == 0u && f.tx[2] == 1u);
#endif
    unsigned writes = f.writes;
    unsigned reserves = f.reserves;
    n = frame(adu, 2u, pdu, sizeof pdu);
    request(&f, adu, n, 0u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
    assert(f.writes == writes && f.reserves == reserves);
    n = frame(adu, 0u, pdu, sizeof pdu);
    request(&f, adu, n, 4u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK && f.reserves == reserves);
#if EMBMODBUS_CFG_ENABLE_FC06
    ++writes;
#endif
    assert(f.writes == writes && f.publishes == 1u);
    const uint8_t read_pdu[] = {3u, 0u, 0u, 0u, 1u};
    n = frame(adu, 0u, read_pdu, sizeof read_pdu);
    request(&f, adu, n, 1u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
    assert(f.reads == 0u && f.writes == writes && f.reserves == reserves);
    n = frame(adu, 1u, pdu, sizeof pdu);
    request(&f, adu, n, 3u);
    f.short_buffer = true;
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.aborts == 1u && f.writes == writes && !f.held);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_SESSION_LOST);
    assert(embmodbus_reset(&f.server) == EMBMODBUS_OK);
    idle(&f);
    f.short_buffer = false;
    request(&f, adu, n, n);
    f.publish_status = EMBMODBUS_SESSION_LOST;
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_SESSION_LOST);
#if EMBMODBUS_CFG_ENABLE_FC06
    ++writes;
#endif
    assert(f.writes == writes && f.publishes == 2u && f.aborts == 1u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_SESSION_LOST && f.writes == writes);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t d;
    assert(embmodbus_get_diag(&f.server, &d) == EMBMODBUS_OK);
    assert(d.tx_waits == 10u && d.address_mismatches == 1u && d.transport_faults == 2u);
    assert(d.published_responses == 1u && d.session_resets == 1u);
#endif
}

static void test_max_and_isolation(void)
{
    fixture_t a, b;
    setup(&a, 1u);
    setup(&b, 2u);
    idle(&a);
    idle(&b);
    uint8_t pdu[253] = {0x41u};
    uint8_t adu[256];
    size_t n = frame(adu, 1u, pdu, sizeof pdu);
    assert(n == sizeof adu);
    request(&a, adu, n, 128u);
    const uint8_t write_pdu[] = {6u, 0u, 0u, 0u, 5u};
    n = frame(adu, 2u, write_pdu, sizeof write_pdu);
    request(&b, adu, n, 5u);
    assert(embmodbus_service(&b.server, b.now) == EMBMODBUS_OK);
    assert(a.publishes == 0u && b.publishes == 1u);
    assert(embmodbus_service(&a.server, a.now) == EMBMODBUS_OK);
    assert(a.tx_used == 5u && a.tx[1] == 0xC1u && a.tx[2] == 1u);
    const uint8_t read_pdu[] = {3u, 0u, 0u, 0u, 125u};
    n = frame(adu, 1u, read_pdu, sizeof read_pdu);
    request(&a, adu, n, 7u);
    assert(embmodbus_service(&a.server, a.now) == EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC03
    assert(a.tx_used == 255u && a.required == 255u && a.tx[2] == 250u);
#else
    assert(a.tx_used == 5u);
#endif
}

/* Check actual FC04 and FC16 framing, errors and full-length writes. */
static void test_other_functions(void)
{
    fixture_t f;
    setup(&f, 1u);
    idle(&f);
    uint8_t adu[256];
    const uint8_t read_pdu[] = {4u, 0u, 0u, 0u, 1u};
    size_t n = frame(adu, 1u, read_pdu, sizeof read_pdu);
    request(&f, adu, n, 4u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC04
    assert(f.reads == 1u && f.tx_used == 7u && f.tx[1] == 4u);
#else
    assert(f.reads == 0u && f.tx[1] == 0x84u && f.tx[2] == 1u);
#endif
    uint8_t write_pdu[252] = {0x10u, 0u, 0u, 0u, 123u, 246u, 0x56u, 0x78u};
    n = frame(adu, 1u, write_pdu, sizeof write_pdu);
    assert(n == 255u);
    request(&f, adu, n, 128u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC16
    assert(f.writes == 1u && f.value == UINT16_C(0x5678));
    assert(f.tx_used == 8u && f.tx[1] == 0x10u && f.tx[5] == 123u);
#else
    assert(f.writes == 0u && f.tx[1] == 0x90u && f.tx[2] == 1u);
#endif
    const unsigned writes = f.writes;
    f.model_result = EMBMODBUS_MODEL_ILLEGAL_ADDRESS;
    request(&f, adu, n, 1u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC16
    assert(f.tx[1] == 0x90u && f.tx[2] == 2u);
    assert(f.writes == writes + 1u && f.value == UINT16_C(0x5678));
#else
    assert(f.writes == writes && f.tx[2] == 1u);
#endif
    const unsigned attempted = f.writes;
    request(&f, adu, n, 3u);
    f.reserve_status = EMBMODBUS_TRANSPORT_FAULT;
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.writes == attempted && !f.held);
    assert(embmodbus_reset(&f.server) == EMBMODBUS_OK);
    idle(&f);
    f.reserve_status = EMBMODBUS_OK;
    f.publish_status = EMBMODBUS_WAIT; /* invalid callback result: fail closed */
    request(&f, adu, n, n);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_TRANSPORT_FAULT);
    const unsigned after_fault = f.writes;
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_SESSION_LOST);
    assert(f.writes == after_fault && !f.held && f.aborts == 0u);
}

/* Public API error guards and invalid function on a CRC-valid ADU. */
static void test_api_guards(void)
{
    fixture_t f;
    setup(&f, 1u);
    const embmodbus_config_t valid = f.server.cfg;
    embmodbus_t fresh = {0};
    assert(embmodbus_init(NULL, &valid) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_init(&fresh, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    for (unsigned i = 0u; i < 7u; ++i) {
        embmodbus_config_t bad = valid;
        switch (i) {
        case 0u: bad.rx = NULL; break;
        case 1u: bad.transport.reserve = NULL; break;
        case 2u: bad.transport.publish = NULL; break;
        case 3u: bad.transport.abort = NULL; break;
        case 4u: bad.unit_id = 0u; break;
        case 5u: bad.unit_id = 248u; break;
        default: bad.rx_capacity = EMBMODBUS_RTU_ADU_MAX - 1u; break;
        }
        assert(embmodbus_init(&fresh, &bad) == EMBMODBUS_INVALID_ARGUMENT);
    }
    assert(embmodbus_service(NULL, 0u) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_service(&fresh, 0u) == EMBMODBUS_INVALID_STATE);
    assert(embmodbus_feed(NULL, NULL, 0u, 0u).status == EMBMODBUS_INVALID_ARGUMENT);
    const embmodbus_feed_result_t bad_feed = embmodbus_feed(&f.server, NULL, 1u, 0u);
    assert(bad_feed.status == EMBMODBUS_INVALID_ARGUMENT && bad_feed.consumed == 0u);
    assert(embmodbus_reset(NULL) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_reset(&fresh) == EMBMODBUS_INVALID_STATE);
    assert(embmodbus_rtu_event(NULL, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_rtu_event(&fresh, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_INVALID_STATE);
    assert(embmodbus_rtu_event(&f.server, (embmodbus_rtu_event_t)99) == EMBMODBUS_INVALID_ARGUMENT);
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t d;
    assert(embmodbus_get_diag(&f.server, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_get_diag(NULL, &d) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_get_diag(&fresh, &d) == EMBMODBUS_INVALID_STATE);
#endif
    idle(&f);
    assert(embmodbus_rtu_event(&f.server, EMBMODBUS_RTU_GAP_15) == EMBMODBUS_OK);
    uint8_t adu[4];
    const uint8_t invalid_fc[] = {0u, 0x80u};
    for (size_t i = 0u; i < sizeof invalid_fc; ++i) {
        const size_t n = frame(adu, 1u, invalid_fc + i, 1u);
        request(&f, adu, n, 2u);
        assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_FRAME_ERROR);
        assert(f.reads == 0u && f.writes == 0u && f.reserves == 0u && f.publishes == 0u);
    }
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    assert(embmodbus_get_diag(&f.server, &d) == EMBMODBUS_OK && d.frame_errors == 2u);
#endif
}

/* Verify broadcast FC16 and malformed broadcast remain response-free. */
static void test_broadcast_multiple(void)
{
    fixture_t f;
    setup(&f, 1u);
    idle(&f);
    uint8_t pdu[] = {0x10u, 0u, 0u, 0u, 1u, 2u, 0x56u, 0x78u};
    uint8_t adu[11];
    size_t n = frame(adu, 0u, pdu, sizeof pdu);
    request(&f, adu, n, 4u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
    assert(f.writes == (unsigned)EMBMODBUS_CFG_ENABLE_FC16);
    assert(f.value == (EMBMODBUS_CFG_ENABLE_FC16 ? 0x5678u : 0x1234u));
    pdu[5] = 4u;
    n = frame(adu, 0u, pdu, sizeof pdu);
    request(&f, adu, n, 4u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
    assert(f.writes == (unsigned)EMBMODBUS_CFG_ENABLE_FC16);
    assert(f.reserves == 0u && f.publishes == 0u && f.aborts == 0u && f.reads == 0u);
}

/* Invalid successful reservation must abort before any application action. */
static void test_null_reservation(void)
{
    fixture_t f;
    setup(&f, 1u);
    idle(&f);
    const uint8_t pdu[] = {6u, 0u, 0u, 0x56u, 0x78u};
    uint8_t adu[8];
    const size_t n = frame(adu, 1u, pdu, sizeof pdu);
    f.null_buffer = true;
    request(&f, adu, n, 4u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.reserves == 1u && f.aborts == 1u && !f.held);
    assert(f.writes == 0u && f.publishes == 0u && f.value == 0x1234u);
    assert(embmodbus_rtu_event(&f.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_SESSION_LOST);
    const embmodbus_feed_result_t rejected = feed(&f, adu, n);
    assert(rejected.status == EMBMODBUS_SESSION_LOST && rejected.consumed == 0u);
    assert(embmodbus_reset(&f.server) == EMBMODBUS_OK);
    f.null_buffer = false;
    idle(&f);
    request(&f, adu, n, 4u);
    assert(embmodbus_service(&f.server, f.now) == EMBMODBUS_OK);
    assert(f.writes == (unsigned)EMBMODBUS_CFG_ENABLE_FC06 && f.publishes == 1u);
}

#endif

int main(void)
{
#if EMBMODBUS_CFG_ENABLE_RTU
    test_timing();
    test_framing();
    test_admission();
    test_max_and_isolation();
    test_other_functions();
    test_api_guards();
    test_broadcast_multiple();
    test_null_reservation();
    puts("RTU lifecycle tests passed");
#else
    puts("RTU disabled: lifecycle tests skipped");
#endif
    return 0;
}
