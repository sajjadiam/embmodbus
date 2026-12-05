/** @file fuzz_server.c
 * @brief Stateful dual-server ownership and transaction oracle.
 */
#include "embmodbus.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>

enum { REG_COUNT = 8, GUARD = 8, STEP = 8 };
typedef struct {
    uint8_t fc, unit;
    uint16_t tid, address, quantity, value;
} request_t;

typedef struct {
    unsigned reads, writes, reserves, publishes, aborts;
} counts_t;

typedef struct {
    embmodbus_t core;
    embmodbus_mode_t mode;
    uint8_t rx[GUARD + EMBMODBUS_MBAP_ADU_MAX + GUARD];
    uint8_t tx[GUARD + EMBMODBUS_MBAP_ADU_MAX + GUARD];
    uint8_t snapshot[EMBMODBUS_MBAP_ADU_MAX];
    uint16_t *regs;
    request_t request;
    counts_t count;
    bool pending, fault, held, reserved;
    size_t used, required;
    unsigned reserve_choice, publish_choice, model_choice;
    uint32_t now;
} endpoint_t;

static uint16_t word(const uint8_t *p)
{
    return (uint16_t)((uint32_t)p[0] * 256u + p[1]);
}

static void put(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v / 256u);
    p[1] = (uint8_t)(v % 256u);
}

/* Independent MSB-first CRC polynomial with reversed input/output bits. */
static uint16_t crc(const uint8_t *p, size_t n)
{
    uint16_t v = UINT16_MAX;
    for (size_t i = 0u; i < n; ++i) {
        for (unsigned b = 0u; b < 8u; ++b) {
            const bool top = (((uint32_t)v >> 15u) ^ ((uint32_t)p[i] >> b)) % 2u != 0u;
            v = (uint16_t)((uint32_t)v << 1u);
            if (top) v = (uint16_t)(v ^ UINT16_C(0x8005));
        }
    }
    uint16_t out = 0u;
    for (unsigned b = 0u; b < 16u; ++b) {
        out = (uint16_t)(((uint32_t)out << 1u) | (v & 1u));
        v = (uint16_t)(v >> 1u);
    }
    return out;
}

static size_t envelope(embmodbus_mode_t mode, const request_t *r,
    const uint8_t *pdu, size_t n, uint8_t *out)
{
    if (mode == EMBMODBUS_RTU) {
        out[0] = r->unit;
        memcpy(out + 1u, pdu, n);
        const uint16_t c = crc(out, n + 1u);
        out[n + 1u] = (uint8_t)c;
        out[n + 2u] = (uint8_t)(c >> 8u);
        return n + 3u;
    }
    put(out, r->tid);
    put(out + 2u, 0u);
    put(out + 4u, (uint16_t)(n + 1u));
    out[6] = r->unit;
    memcpy(out + 7u, pdu, n);
    return n + 7u;
}

static bool is_read(uint8_t fc)
{
    return fc == 3u || fc == 4u;
}

static bool broadcast(const endpoint_t *e)
{
    return e->mode == EMBMODBUS_RTU && e->request.unit == 0u;
}

static uint8_t syntax_exception(const request_t *r)
{
    if (r->fc == 0x41u) return 1u;
    if (r->quantity == 0u) return 3u;
    return 0u;
}

static embmodbus_model_result_t model_result(const endpoint_t *e)
{
    if ((uint32_t)e->request.address + e->request.quantity > REG_COUNT ||
        e->model_choice == 1u) return EMBMODBUS_MODEL_ILLEGAL_ADDRESS;
    return e->model_choice == 2u ? EMBMODBUS_MODEL_FAILURE : EMBMODBUS_MODEL_OK;
}

static void metadata(const endpoint_t *e, const embmodbus_request_t *r)
{
    const request_t *q = &e->request;
    assert(e->pending && r->mode == e->mode && r->unit_id == q->unit);
    assert(r->broadcast == broadcast(e) && r->function == q->fc);
    assert(r->address == q->address && r->quantity == q->quantity);
    assert(r->transaction_id == (e->mode == EMBMODBUS_RTU ? 0u : q->tid));
    assert(r->table == (q->fc == 4u ? EMBMODBUS_INPUT : EMBMODBUS_HOLDING));
    assert(e->reserved != r->broadcast);
}

static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    endpoint_t *e = user;
    metadata(e, r);
    assert(is_read(r->function) && !r->broadcast && out->quantity == r->quantity);
    ++e->count.reads;
    const embmodbus_model_result_t result = model_result(e);
    if (result == EMBMODBUS_MODEL_OK) {
        for (uint16_t i = 0u; i < r->quantity; ++i) {
            assert(out->bytes[(size_t)i * 2u] == 0u &&
                   out->bytes[(size_t)i * 2u + 1u] == 0u);
            const uint16_t value = e->regs[(size_t)r->address + i];
            assert(embmodbus_regs_set(out, i,
                r->table == EMBMODBUS_INPUT ? (uint16_t)(value ^ UINT16_MAX) : value));
        }
    }
    return result;
}

static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    endpoint_t *e = user;
    metadata(e, r);
    assert(!is_read(r->function) && in->quantity == r->quantity);
    ++e->count.writes;
    const embmodbus_model_result_t result = model_result(e);
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        uint16_t value = 0u;
        assert(embmodbus_regs_get(in, i, &value));
        assert(value == (uint16_t)((uint32_t)e->request.value + i));
        if (result == EMBMODBUS_MODEL_OK) e->regs[(size_t)r->address + i] = value;
    }
    return result;
}

static embmodbus_status_t reserve_result(const endpoint_t *e)
{
    if (e->held || e->reserve_choice == 1u) return EMBMODBUS_WAIT;
    if (e->reserve_choice == 2u) return EMBMODBUS_SESSION_LOST;
    if (e->reserve_choice == 3u) return EMBMODBUS_TRANSPORT_FAULT;
    return EMBMODBUS_OK;
}

static embmodbus_status_t publish_result(const endpoint_t *e)
{
    if (e->publish_choice == 1u) return EMBMODBUS_SESSION_LOST;
    if (e->publish_choice == 2u) return EMBMODBUS_TRANSPORT_FAULT;
    return EMBMODBUS_OK;
}

static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    endpoint_t *e = user;
    ++e->count.reserves;
    assert(e->pending && !e->reserved && !broadcast(e));
    assert(required == e->required && required <= EMBMODBUS_MBAP_ADU_MAX);
    const embmodbus_status_t result = reserve_result(e);
    if (result != EMBMODBUS_OK) return result;
    memset(e->tx + GUARD, 0xa5, EMBMODBUS_MBAP_ADU_MAX);
    e->reserved = true;
    *tx = (embmodbus_tx_t){e->reserve_choice == 5u ? NULL : e->tx + GUARD,
        e->reserve_choice == 4u ? required - 1u : required, e};
    return EMBMODBUS_OK;
}

static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t used)
{
    endpoint_t *e = user;
    assert(e->reserved && !e->held && tx->cookie == e && tx->data == e->tx + GUARD);
    assert(used > 0u && used <= tx->capacity && tx->capacity == e->required);
    ++e->count.publishes;
    e->reserved = false;
    /* Even failed publication may retain storage until an explicit fence. */
    e->held = true;
    e->used = used;
    memcpy(e->snapshot, tx->data, EMBMODBUS_MBAP_ADU_MAX);
    return publish_result(e);
}

static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    endpoint_t *e = user;
    assert(e->reserved && !e->held && tx->cookie == e);
    assert(e->reserve_choice == 4u || e->reserve_choice == 5u);
    ++e->count.aborts;
    e->reserved = false;
}

static void init(endpoint_t *e, embmodbus_mode_t mode, uint16_t *regs)
{
    *e = (endpoint_t){0};
    e->mode = mode;
    e->regs = regs;
    e->now = UINT32_MAX - 100u;
    memset(e->rx, 0x5a, sizeof e->rx);
    memset(e->tx, 0x5a, sizeof e->tx);
    const embmodbus_config_t config = {.mode = mode, .unit_id = 1u,
        .rx = e->rx + GUARD, .rx_capacity = EMBMODBUS_MBAP_ADU_MAX,
        .mbap_timeout_us = 100u, .model = {e, read_regs, write_regs},
        .transport = {e, reserve, publish, abort_tx}};
    assert(embmodbus_init(&e->core, &config) == EMBMODBUS_OK);
    if (mode == EMBMODBUS_RTU)
        assert(embmodbus_rtu_event(&e->core, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
}

static void same_counts(counts_t a, counts_t b)
{
    assert(a.reads == b.reads && a.writes == b.writes && a.reserves == b.reserves &&
           a.publishes == b.publishes && a.aborts == b.aborts);
}

static void guards(const endpoint_t *e)
{
    for (size_t i = 0u; i < GUARD; ++i) {
        assert(e->rx[i] == 0x5au && e->tx[i] == 0x5au);
        assert(e->rx[GUARD + EMBMODBUS_MBAP_ADU_MAX + i] == 0x5au &&
               e->tx[GUARD + EMBMODBUS_MBAP_ADU_MAX + i] == 0x5au);
    }
    assert(!e->reserved);
    if (e->held)
        assert(memcmp(e->snapshot, e->tx + GUARD, sizeof e->snapshot) == 0);
}

/* Generate one complete, CRC-correct ADU with a variable input split. */
static void submit(endpoint_t *e, const uint8_t *p)
{
    if (e->fault || e->pending) {
        const counts_t before = e->count;
        const uint8_t byte = 0u;
        const embmodbus_feed_result_t result = embmodbus_feed(&e->core, &byte, 1u, e->now++);
        assert(result.consumed == 0u && result.status ==
            (e->fault ? EMBMODBUS_SESSION_LOST : EMBMODBUS_WAIT));
        same_counts(before, e->count);
        return;
    }
    static const uint8_t fc[] = {3u, 4u, 6u, 16u, 0x41u, 3u};
    const uint8_t selection = (uint8_t)(p[1] % sizeof fc);
    request_t q = {.fc = fc[selection], .unit = p[2], .tid = word(p + 3u),
        .address = (uint16_t)(p[5] % 10u), .quantity = 1u, .value = word(p + 6u)};
    if (e->mode == EMBMODBUS_RTU) q.unit = (uint8_t)(p[2] % 3u);
    if (q.fc == 16u || is_read(q.fc)) q.quantity = (uint16_t)(1u + p[4] % REG_COUNT);
    if (selection == 5u) q.quantity = 0u;
    e->request = q;
    uint8_t body[6 + 2 * REG_COUNT] = {q.fc};
    put(body + 1u, q.address);
    put(body + 3u, q.fc == 6u ? q.value : q.quantity);
    size_t n = q.fc == 0x41u ? 1u : 5u;
    if (q.fc == 16u) {
        body[5] = (uint8_t)(2u * q.quantity);
        for (uint16_t j = 0u; j < q.quantity; ++j)
            put(body + 6u + (size_t)j * 2u, (uint16_t)((uint32_t)q.value + j));
        n = 6u + (size_t)q.quantity * 2u;
    }
    uint8_t adu[EMBMODBUS_MBAP_ADU_MAX];
    const size_t len = envelope(e->mode, &q, body, n, adu);
    const size_t cut = (size_t)p[6] % (len + 1u);
    const counts_t before = e->count;
    embmodbus_feed_result_t f = embmodbus_feed(&e->core, adu, cut, e->now++);
    assert(f.status == EMBMODBUS_OK && f.consumed == cut);
    f = embmodbus_feed(&e->core, adu + cut, len - cut, e->now++);
    /* An empty second MBAP feed may observe an already complete ADU. */
    assert(f.consumed == len - cut);
    assert(f.status == ((e->mode == EMBMODBUS_MBAP && cut == len) ?
        EMBMODBUS_WAIT : EMBMODBUS_OK));
    if (e->mode == EMBMODBUS_RTU) {
        assert(embmodbus_rtu_event(&e->core, EMBMODBUS_RTU_GAP_15) == EMBMODBUS_OK);
        assert(embmodbus_rtu_event(&e->core, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
    }
    e->pending = true;
    same_counts(before, e->count);
    f = embmodbus_feed(&e->core, adu, len, e->now++);
    assert(f.status == EMBMODBUS_WAIT && f.consumed == 0u);
}

/* Predict exactly one owner service from a transaction-level model. */
static void service(endpoint_t *e, uint16_t *reference, const uint8_t *p)
{
    counts_t want = e->count;
    e->reserve_choice = p[1] % 6u;
    e->publish_choice = p[2] % 3u;
    e->model_choice = p[3] % 3u;
    embmodbus_status_t expected = EMBMODBUS_OK;
    bool execute = false, response = false, retire = false, new_fault = false;
    const request_t *r = &e->request;
    uint8_t ex = syntax_exception(r);
    const bool bc = broadcast(e);
    const bool read = is_read(r->fc);
    if (e->fault) {
        expected = EMBMODBUS_SESSION_LOST;
    } else if (e->pending) {
        if (e->mode == EMBMODBUS_RTU && r->unit == 2u) {
            retire = true;
        } else if (bc) {
            retire = true;
            execute = ex == 0u && !read;
        } else {
            const size_t overhead = e->mode == EMBMODBUS_RTU ? 3u : 7u;
            e->required = overhead + (ex != 0u ? 2u : read ?
                2u + (size_t)r->quantity * 2u : 5u);
            ++want.reserves;
            expected = reserve_result(e);
            if (expected != EMBMODBUS_WAIT) {
                retire = true;
                if (expected != EMBMODBUS_OK) new_fault = true;
                else if (e->reserve_choice >= 4u) {
                    ++want.aborts;
                    expected = EMBMODBUS_TRANSPORT_FAULT;
                    new_fault = true;
                } else {
                    execute = ex == 0u;
                    response = true;
                    ++want.publishes;
                    expected = publish_result(e);
                    new_fault = expected != EMBMODBUS_OK;
                }
            }
        }
    }
    uint8_t body[2 + 2 * REG_COUNT] = {r->fc};
    size_t n = 0u;
    if (execute) {
        if (read) ++want.reads; else ++want.writes;
        /* Reference map is separate from application callback storage. */
        const bool invalid = (uint32_t)r->address + r->quantity > REG_COUNT;
        ex = invalid || e->model_choice == 1u ? 2u : e->model_choice == 2u ? 4u : 0u;
        if (ex == 0u && !read) {
            for (uint16_t i = 0u; i < r->quantity; ++i)
                reference[(size_t)r->address + i] = (uint16_t)((uint32_t)r->value + i);
        }
    }
    if (response) {
        if (ex != 0u) {
            body[0] = (uint8_t)(r->fc | 0x80u);
            body[1] = ex;
            n = 2u;
        } else if (read) {
            body[1] = (uint8_t)(2u * r->quantity);
            for (uint16_t i = 0u; i < r->quantity; ++i) {
                const uint16_t v = reference[(size_t)r->address + i];
                put(body + 2u + (size_t)i * 2u,
                    r->fc == 4u ? (uint16_t)(v ^ UINT16_MAX) : v);
            }
            n = 2u + (size_t)r->quantity * 2u;
        } else {
            put(body + 1u, r->address);
            put(body + 3u, r->fc == 6u ? r->value : r->quantity);
            n = 5u;
        }
    }
    const bool old_held = e->held;
    assert(embmodbus_service(&e->core, e->now++) == expected);
    same_counts(want, e->count);
    assert(e->held == (old_held || response));
    if (response) {
        uint8_t wire[EMBMODBUS_MBAP_ADU_MAX];
        const size_t len = envelope(e->mode, r, body, n, wire);
        assert(e->used == len && memcmp(wire, e->tx + GUARD, len) == 0);
        /* Failed reads may have written reserved bytes, but not beyond reservation. */
        for (size_t i = e->required; i < EMBMODBUS_MBAP_ADU_MAX; ++i)
            assert(e->tx[GUARD + i] == 0xa5u);
    }
    if (retire) e->pending = false;
    if (new_fault) e->fault = true;
}

static void reset(endpoint_t *e)
{
    /* Explicitly fence simulated transport ownership before core reset. */
    guards(e);
    e->held = false;
    const counts_t before = e->count;
    assert(embmodbus_reset(&e->core) == EMBMODBUS_OK);
    e->fault = false;
    e->pending = false;
    if (e->mode == EMBMODBUS_RTU)
        assert(embmodbus_rtu_event(&e->core, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
    same_counts(before, e->count);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size > 1024u) return 0;
    uint16_t regs[REG_COUNT] = {0}, reference[REG_COUNT] = {0};
    endpoint_t e[2];
    init(&e[0], EMBMODBUS_RTU, regs);
    init(&e[1], EMBMODBUS_MBAP, regs);
    for (size_t i = 0u; i + STEP <= size; i += STEP) {
        const uint8_t *p = data + i;
        const unsigned which = p[0] & 1u;
        endpoint_t *a = &e[which], *b = &e[which ^ 1u];
        const counts_t other = b->count;
        uint8_t other_rx[sizeof b->rx], other_tx[sizeof b->tx];
        memcpy(other_rx, b->rx, sizeof other_rx);
        memcpy(other_tx, b->tx, sizeof other_tx);
        const counts_t before = a->count;
        const unsigned op = (p[0] >> 1u) % 8u;
        switch (op) {
        case 0u: case 1u: submit(a, p); break;
        case 2u: case 3u: case 4u: service(a, reference, p); break;
        case 5u: guards(a); a->held = false; break;
        case 6u: reset(a); break;
        default:
            if (a->mode == EMBMODBUS_RTU && !a->fault) {
                assert(embmodbus_rtu_event(&a->core, EMBMODBUS_RTU_RX_FAULT) ==
                    EMBMODBUS_FRAME_ERROR);
                a->pending = false;
                assert(embmodbus_rtu_event(&a->core, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_OK);
            }
            break;
        }
        if (op < 2u || op > 4u) same_counts(before, a->count);
        same_counts(other, b->count);
        assert(memcmp(other_rx, b->rx, sizeof other_rx) == 0);
        assert(memcmp(other_tx, b->tx, sizeof other_tx) == 0);
        assert(memcmp(regs, reference, sizeof regs) == 0);
        guards(a);
        guards(b);
    }
    return 0;
}
