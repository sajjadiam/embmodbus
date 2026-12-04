/** @file fuzz_pdu.c
 * @brief Specification-driven PDU oracle, independent of production plan fields.
 */
#include "embmodbus_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REQUIRE(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); \
} } while (0)

typedef struct {
    uint8_t fc;
    bool enabled;
    bool read;
    uint16_t limit;
} rule_t;

static const rule_t rules[] = {
    {3u, EMBMODBUS_CFG_ENABLE_FC03 != 0, true, 125u},
    {4u, EMBMODBUS_CFG_ENABLE_FC04 != 0, true, 125u},
    {6u, EMBMODBUS_CFG_ENABLE_FC06 != 0, false, 1u},
    {16u, EMBMODBUS_CFG_ENABLE_FC16 != 0, false, 123u}
};

typedef struct {
    embmodbus_request_t request;
    const uint8_t *values;
    bool read;
    uint8_t exception;
    size_t required;
} expected_t;

static uint16_t word(const uint8_t *p)
{
    return (uint16_t)((uint32_t)p[0] * 256u + p[1]);
}

static void put(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v / 256u);
    p[1] = (uint8_t)(v % 256u);
}

/* Application protocol V1.1b3 sections 6.3, 6.4, 6.6, 6.12 and 7.
 * Project-specific invalid-frame and metadata precedence is intentional.
 */
static embmodbus_status_t oracle(const uint8_t *p, size_t n,
    const embmodbus_request_t *meta, expected_t *e)
{
    if (n == 0u || n > 253u || p[0] == 0u || p[0] > 127u) {
        return EMBMODBUS_FRAME_ERROR;
    }
    switch (meta->mode) {
    case EMBMODBUS_RTU:
        if (meta->unit_id > 247u || (meta->unit_id == 0u) != meta->broadcast) {
            return EMBMODBUS_INVALID_ARGUMENT;
        }
        break;
    case EMBMODBUS_MBAP:
        if (meta->broadcast) {
            return EMBMODBUS_INVALID_ARGUMENT;
        }
        break;
    default:
        return EMBMODBUS_INVALID_ARGUMENT;
    }
    e->request = *meta;
    e->request.function = p[0];
    e->request.transaction_id = meta->mode == EMBMODBUS_RTU ? 0u : meta->transaction_id;
    const rule_t *rule = NULL;
    for (size_t i = 0u; i < sizeof rules / sizeof rules[0]; ++i) {
        if (rules[i].fc == p[0] && rules[i].enabled) {
            rule = &rules[i];
            break;
        }
    }
    e->exception = 1u;
    if (rule != NULL) {
        e->exception = 3u;
        const bool multiple = rule->fc == 16u;
        if ((multiple && n >= 6u) || (!multiple && n == 5u)) {
            const uint16_t qty = rule->fc == 6u ? 1u : word(p + 3u);
            const uint16_t addr = word(p + 1u);
            if (qty != 0u && qty <= rule->limit &&
                (!multiple || (n == 6u + (size_t)qty * 2u &&
                               (size_t)p[5] == n - 6u))) {
                /* Subtraction avoids 16-bit address rollover. */
                if ((uint32_t)qty > UINT32_C(65536) - (uint32_t)addr) {
                    e->exception = 2u;
                } else {
                    e->exception = 0u;
                    e->read = rule->read;
                    e->request.address = addr;
                    e->request.quantity = qty;
                    e->request.table = rule->fc == 4u ? EMBMODBUS_INPUT : EMBMODBUS_HOLDING;
                    if (!rule->read) {
                        e->values = p + (multiple ? 6u : 3u);
                    }
                }
            }
        }
    }
    e->required = meta->broadcast ? 0u : e->exception != 0u ? 2u :
        e->read ? 2u + (size_t)e->request.quantity * 2u : 5u;
    return EMBMODBUS_OK;
}

static void metadata_equal(const embmodbus_request_t *a, const embmodbus_request_t *b)
{
    REQUIRE(a->mode == b->mode && a->unit_id == b->unit_id);
    REQUIRE(a->transaction_id == b->transaction_id && a->broadcast == b->broadcast);
    REQUIRE(a->function == b->function && a->table == b->table);
    REQUIRE(a->address == b->address && a->quantity == b->quantity);
}

typedef struct {
    const expected_t *expected;
    embmodbus_model_result_t result;
    unsigned reads;
    unsigned writes;
    unsigned commits;
    uint16_t committed[123];
} model_t;

static uint16_t read_value(uint16_t addr, uint16_t i)
{
    return (uint16_t)(((uint32_t)addr + i) ^ UINT32_C(0xa55a));
}

static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    model_t *m = user;
    REQUIRE(m->expected->exception == 0u && m->expected->read && !r->broadcast);
    metadata_equal(r, &m->expected->request);
    REQUIRE(++m->reads == 1u && m->writes == 0u);
    REQUIRE(out->quantity == r->quantity && out->bytes != NULL);
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        REQUIRE(word(out->bytes + (size_t)i * 2u) == 0u);
        if (m->result == EMBMODBUS_MODEL_OK) {
            REQUIRE(embmodbus_regs_set(out, i, read_value(r->address, i)));
        }
    }
    REQUIRE(!embmodbus_regs_set(out, r->quantity, 0u));
    return m->result;
}

static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    model_t *m = user;
    REQUIRE(m->expected->exception == 0u && !m->expected->read);
    metadata_equal(r, &m->expected->request);
    REQUIRE(++m->writes == 1u && m->reads == 0u);
    REQUIRE(in->quantity == r->quantity && in->bytes != NULL);
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        uint16_t value = 0u;
        REQUIRE(embmodbus_regs_get(in, i, &value));
        REQUIRE(value == word(m->expected->values + (size_t)i * 2u));
        if (m->result == EMBMODBUS_MODEL_OK) {
            m->committed[i] = value;
        }
    }
    uint16_t unused = 0u;
    REQUIRE(!embmodbus_regs_get(in, r->quantity, &unused));
    if (m->result == EMBMODBUS_MODEL_OK) {
        ++m->commits;
    }
    return m->result;
}

/* Six control bytes, then 0..254 arbitrary PDU bytes.
 * Byte 0: mode (low two bits), broadcast (bit 2).
 * Byte 1: unit ID; bytes 2..3: transaction ID.
 * Byte 4: model result (low two bits), missing read/write (bits 2/3).
 * Byte 5: storage policy (low two bits), extra capacity (upper six bits).
 */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 6u || size > 260u) {
        return 0;
    }
    const size_t n = size - 6u;
    const uint8_t *pdu = data + 6u;
    uint8_t snapshot[254];
    memcpy(snapshot, pdu, n);
    const unsigned mode = data[0] & 3u;
    const embmodbus_request_t meta = {
        .mode = mode == 0u ? EMBMODBUS_MBAP :
                mode == 1u ? EMBMODBUS_RTU : (embmodbus_mode_t)99,
        .unit_id = data[1], .transaction_id = word(data + 2u),
        .broadcast = (data[0] & 4u) != 0u
    };
    expected_t e = {0};
    const embmodbus_status_t want = oracle(pdu, n, &meta, &e);
    embmodbus_pdu_plan_t plan;
    REQUIRE(embmodbus_pdu_prepare(pdu, n, &meta, &plan) == want);
    REQUIRE(memcmp(snapshot, pdu, n) == 0);
    if (want != EMBMODBUS_OK) {
        return 0;
    }

    REQUIRE(plan.exception == e.exception && plan.required == e.required);
    REQUIRE(plan.request.mode == e.request.mode && plan.request.unit_id == e.request.unit_id);
    REQUIRE(plan.request.transaction_id == e.request.transaction_id);
    REQUIRE(plan.request.function == e.request.function && plan.request.broadcast == e.request.broadcast);
    if (e.exception == 0u) {
        metadata_equal(&plan.request, &e.request);
        REQUIRE(plan.values == e.values);
    }

    model_t m = {.expected = &e, .result = (embmodbus_model_result_t)(data[4] & 3u)};
    const bool missing_read = (data[4] & 4u) != 0u;
    const bool missing_write = (data[4] & 8u) != 0u;
    const embmodbus_model_t model = {
        &m, missing_read ? NULL : read_regs, missing_write ? NULL : write_regs
    };
    const unsigned storage = data[5] & 3u;
    const size_t extra = (size_t)(data[5] >> 2u) + 1u;
    const size_t capacity = storage == 1u && e.required > 0u ? e.required - 1u :
                            storage == 2u ? e.required + extra : e.required;
    /* Exact-sized host allocation lets ASan detect writes beyond capacity. */
    uint8_t *out = storage == 3u || capacity == 0u ? NULL : malloc(capacity);
    if (storage != 3u && capacity != 0u) {
        REQUIRE(out != NULL);
        memset(out, 0xa5, capacity);
    }
    embmodbus_pdu_response_t response = {out, capacity, SIZE_MAX};
    const bool rejected = !meta.broadcast && (out == NULL || capacity < e.required);
    const embmodbus_status_t status = embmodbus_pdu_execute(&plan, &model, &response);
    REQUIRE(status == (rejected ? EMBMODBUS_INVALID_ARGUMENT : EMBMODBUS_OK));

    const bool eligible = !rejected && e.exception == 0u && !(meta.broadcast && e.read);
    const bool called = eligible && !(e.read ? missing_read : missing_write);
    REQUIRE(m.reads == (unsigned)(called && e.read));
    REQUIRE(m.writes == (unsigned)(called && !e.read));
    const bool committed = called && !e.read && m.result == EMBMODBUS_MODEL_OK;
    REQUIRE(m.commits == (unsigned)committed);
    for (size_t i = 0u; i < sizeof m.committed / sizeof m.committed[0]; ++i) {
        const uint16_t value = committed && i < e.request.quantity ?
            word(e.values + 2u * i) : 0u;
        REQUIRE(m.committed[i] == value);
    }

    uint8_t expected[253] = {0};
    size_t used = 0u;
    if (!rejected && !meta.broadcast) {
        uint8_t ex = e.exception;
        if (ex == 0u && !called) {
            ex = 4u;
        } else if (ex == 0u && m.result != EMBMODBUS_MODEL_OK) {
            ex = m.result == EMBMODBUS_MODEL_ILLEGAL_ADDRESS ? 2u : 4u;
        }
        if (ex != 0u) {
            expected[0] = (uint8_t)(pdu[0] + 128u);
            expected[1] = ex;
            used = 2u;
        } else if (e.read) {
            expected[0] = pdu[0];
            expected[1] = (uint8_t)(e.request.quantity * 2u);
            for (uint16_t i = 0u; i < e.request.quantity; ++i) {
                put(expected + 2u + (size_t)i * 2u, read_value(e.request.address, i));
            }
            used = 2u + (size_t)e.request.quantity * 2u;
        } else {
            memcpy(expected, pdu, 5u);
            used = 5u;
        }
    }
    REQUIRE(response.used == used && used <= capacity);
    if (used != 0u) {
        REQUIRE(out != NULL && memcmp(out, expected, used) == 0);
    }
    /* A failed read may clear reserved bytes, but cannot exceed the reservation. */
    if (out != NULL) {
        const size_t untouched = rejected || meta.broadcast ? 0u : e.required;
        for (size_t i = untouched; i < capacity; ++i) {
            REQUIRE(out[i] == 0xa5u);
        }
    }
    REQUIRE(memcmp(snapshot, pdu, n) == 0);
    free(out);
    return 0;
}
