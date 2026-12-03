/** @file test_protocol.c
 * @brief Deterministic host verification of Phase 2 only.
 */
#include "embmodbus_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(EXIT_FAILURE); } } while (0)

#if EMBMODBUS_CFG_ENABLE_RTU
/* Independent MSB-first polynomial division with explicit bit reversal. */
static uint16_t reverse16(uint16_t x)
{
    uint16_t y = 0u;
    for (unsigned int i = 0u; i < 16u; ++i) {
        y = (uint16_t)(((uint32_t)y << 1u) | (x & 1u));
        x = (uint16_t)(x >> 1u);
    }
    return y;
}

static uint16_t crc_reference(uint16_t seed, const uint8_t *p, size_t n)
{
    uint16_t r = reverse16(seed);
    for (size_t i = 0u; i < n; ++i) {
        for (unsigned int b = 0u; b < 8u; ++b) {
            const bool top = (((uint32_t)r >> 15u) ^ ((uint32_t)p[i] >> b)) % 2u != 0u;
            r = (uint16_t)((uint32_t)r << 1u);
            if (top) { r = (uint16_t)(r ^ UINT16_C(0x8005)); }
        }
    }
    return reverse16(r);
}

static void test_crc(void)
{
    const uint8_t golden[] = "123456789";
    const uint8_t request[] = {1u, 3u, 0u, 0u, 0u, 2u, 0xC4u, 0x0Bu};
    CHECK(embmodbus_crc_update(EMBMODBUS_CRC_INIT, golden, 9u) == 0x4B37u);
    CHECK(embmodbus_crc_update(EMBMODBUS_CRC_INIT, request, 6u) == 0x0BC4u);
    CHECK(embmodbus_crc_update(EMBMODBUS_CRC_INIT, request, sizeof request) == 0u);
    CHECK(embmodbus_crc_update(0x4321u, NULL, 0u) == 0x4321u);
    uint32_t rng = UINT32_C(0x13DEAC42);
    uint8_t buf[256];
    for (size_t trial = 0u; trial < 4096u; ++trial) {
        const size_t n = trial % 257u;
        for (size_t i = 0u; i < n; ++i) {
            rng = rng * UINT32_C(1664525) + UINT32_C(1013904223);
            buf[i] = (uint8_t)(rng >> 24u);
        }
        const uint16_t seed = (uint16_t)rng;
        const uint16_t expected = crc_reference(seed, buf, n);
        CHECK(embmodbus_crc_update(seed, buf, n) == expected);
        const size_t cut = n / 2u;
        CHECK(embmodbus_crc_update(embmodbus_crc_update(seed, buf, cut), buf + cut, n - cut) == expected);
    }
    for (size_t cut = 0u; cut <= 9u; ++cut) {
        CHECK(embmodbus_crc_update(embmodbus_crc_update(EMBMODBUS_CRC_INIT, golden, cut), golden + cut, 9u - cut) == 0x4B37u);
    }
}
#endif

typedef struct {
    unsigned int reads;
    unsigned int writes;
    embmodbus_request_t last;
    uint16_t values[EMBMODBUS_WRITE_MAX];
    embmodbus_model_result_t result;
} fake_t;

static embmodbus_model_result_t read_model(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    fake_t *f = user;
    ++f->reads;
    f->last = *r;
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        CHECK(out->bytes[(size_t)i * 2u] == 0u && out->bytes[(size_t)i * 2u + 1u] == 0u);
        CHECK(embmodbus_regs_set(out, i, (uint16_t)((uint32_t)r->address + i)));
    }
    CHECK(!embmodbus_regs_set(out, r->quantity, 0u));
    return f->result;
}

static embmodbus_model_result_t write_model(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fake_t *f = user;
    ++f->writes;
    f->last = *r;
    if (f->result != EMBMODBUS_MODEL_OK) { return f->result; }
    for (uint16_t i = 0u; i < r->quantity; ++i) {
        CHECK(embmodbus_regs_get(in, i, &f->values[i]));
    }
    uint16_t value = 0u;
    CHECK(!embmodbus_regs_get(in, r->quantity, &value));
    return EMBMODBUS_MODEL_OK;
}

static void expect_exception(const uint8_t *pdu, size_t n, uint8_t ex)
{
    const embmodbus_request_t meta = {.mode = EMBMODBUS_MBAP, .unit_id = 0u, .transaction_id = 42u};
    embmodbus_pdu_plan_t plan;
    fake_t f = {0};
    const embmodbus_model_t model = {&f, read_model, write_model};
    uint8_t bytes[2] = {0};
    embmodbus_pdu_response_t response = {bytes, sizeof bytes, 0u};
    CHECK(embmodbus_pdu_prepare(pdu, n, &meta, &plan) == EMBMODBUS_OK);
    CHECK(plan.required == 2u && plan.exception == ex);
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
    CHECK(response.used == 2u && bytes[0] == (uint8_t)(pdu[0] | 0x80u) && bytes[1] == ex);
    CHECK(f.reads == 0u && f.writes == 0u);
}

static void test_read(uint8_t fc, bool enabled)
{
    uint8_t pdu[] = {fc, 0xFFu, 0x83u, 0u, 125u};
    if (!enabled) { expect_exception(pdu, sizeof pdu, 1u); return; }
    const embmodbus_request_t meta = {.mode = EMBMODBUS_MBAP, .unit_id = 0u, .transaction_id = 0x9876u};
    embmodbus_pdu_plan_t plan;
    fake_t f = {0};
    const embmodbus_model_t model = {&f, read_model, write_model};
    uint8_t bytes[254];
    memset(bytes, 0xAA, sizeof bytes);
    embmodbus_pdu_response_t response = {bytes, 251u, 0u};
    CHECK(embmodbus_pdu_prepare(pdu, sizeof pdu, &meta, &plan) == EMBMODBUS_OK);
    CHECK(plan.required == 252u && f.reads == 0u);
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_INVALID_ARGUMENT);
    CHECK(f.reads == 0u);
    response.capacity = 252u;
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
    CHECK(response.used == 252u && f.reads == 1u && f.writes == 0u);
    CHECK(bytes[0] == fc && bytes[1] == 250u && bytes[252] == 0xAAu);
    CHECK(embmodbus_be16_get(bytes + 2u) == 0xFF83u && embmodbus_be16_get(bytes + 250u) == 0xFFFFu);
    CHECK(f.last.transaction_id == 0x9876u && !f.last.broadcast && f.last.unit_id == 0u);
    CHECK(f.last.table == (fc == 3u ? EMBMODBUS_HOLDING : EMBMODBUS_INPUT));
    f.result = EMBMODBUS_MODEL_ILLEGAL_ADDRESS;
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
    CHECK(response.used == 2u && bytes[1] == 2u);
    f.result = EMBMODBUS_MODEL_FAILURE;
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
    CHECK(response.used == 2u && bytes[1] == 4u);
    pdu[2] = 0x84u;
    expect_exception(pdu, sizeof pdu, 2u);
    pdu[4] = 126u;
    expect_exception(pdu, sizeof pdu, 3u);
    pdu[4] = 0u;
    expect_exception(pdu, sizeof pdu, 3u);
    expect_exception(pdu, 4u, 3u);
}

static void test_write(uint8_t fc, bool enabled)
{
    uint8_t pdu[252] = {fc, 0xFFu, 0xFFu, 0xABu, 0xCDu};
    const bool multiple = fc == 0x10u;
    const size_t n = multiple ? sizeof pdu : 5u;
    if (multiple) {
        pdu[2] = 0x85u;
        pdu[3] = 0u; pdu[4] = 123u; pdu[5] = 246u;
        for (size_t i = 0u; i < 123u; ++i) {
            embmodbus_be16_put(pdu + 6u + i * 2u, (uint16_t)(0x100u + i));
        }
    }
    if (!enabled) { expect_exception(pdu, n, 1u); return; }
    embmodbus_request_t meta = {.mode = EMBMODBUS_RTU, .unit_id = 1u};
    embmodbus_pdu_plan_t plan;
    fake_t f = {0};
    const embmodbus_model_t model = {&f, read_model, write_model};
    uint8_t bytes[6] = {0u, 0u, 0u, 0u, 0u, 0xAAu};
    embmodbus_pdu_response_t response = {bytes, 4u, 0u};
    CHECK(embmodbus_pdu_prepare(pdu, n, &meta, &plan) == EMBMODBUS_OK && plan.required == 5u);
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_INVALID_ARGUMENT && f.writes == 0u);
    response.capacity = 5u;
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
    CHECK(f.writes == 1u && f.reads == 0u && response.used == 5u && memcmp(bytes, pdu, 5u) == 0 && bytes[5] == 0xAAu);
    CHECK(f.values[0] == (multiple ? 0x100u : 0xABCDu));
    if (multiple) { CHECK(f.values[122] == 0x17Au); }
    f.result = EMBMODBUS_MODEL_FAILURE;
    CHECK(embmodbus_pdu_prepare(pdu, n, &meta, &plan) == EMBMODBUS_OK);
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
    CHECK(f.writes == 2u && response.used == 2u && bytes[1] == 4u);
    CHECK(f.values[0] == (multiple ? 0x100u : 0xABCDu));
    f.result = EMBMODBUS_MODEL_OK;
    meta.unit_id = 0u; meta.broadcast = true;
    CHECK(embmodbus_pdu_prepare(pdu, n, &meta, &plan) == EMBMODBUS_OK && plan.required == 0u);
    response = (embmodbus_pdu_response_t){0};
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK && response.used == 0u && f.writes == 3u);
    if (multiple) {
        pdu[2] = 0x86u;
        expect_exception(pdu, n, 2u);
        pdu[5] = 245u;
        expect_exception(pdu, n, 3u);
        CHECK(embmodbus_pdu_prepare(pdu, n, &meta, &plan) == EMBMODBUS_OK);
        CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK && f.writes == 3u);
        pdu[4] = 124u; pdu[5] = 248u;
        expect_exception(pdu, n, 3u);
    }
    expect_exception(pdu, n - 1u, 3u);
}

static void test_invalid(void)
{
    const embmodbus_request_t meta = {.mode = EMBMODBUS_RTU, .unit_id = 0u, .broadcast = true};
    embmodbus_pdu_plan_t plan;
    uint8_t pdu[254] = {3u, 0u, 0u, 0u, 1u};
    fake_t f = {0};
    const embmodbus_model_t model = {&f, read_model, write_model};
    embmodbus_pdu_response_t response = {0};
    CHECK(embmodbus_pdu_prepare(pdu, 5u, &meta, &plan) == EMBMODBUS_OK);
    CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK && response.used == 0u && f.reads == 0u);
    CHECK(embmodbus_pdu_prepare(pdu, 0u, &meta, &plan) == EMBMODBUS_FRAME_ERROR);
    CHECK(embmodbus_pdu_prepare(pdu, sizeof pdu, &meta, &plan) == EMBMODBUS_FRAME_ERROR);
    CHECK(embmodbus_pdu_prepare(NULL, 5u, &meta, &plan) == EMBMODBUS_INVALID_ARGUMENT);
    pdu[0] = 0x83u;
    CHECK(embmodbus_pdu_prepare(pdu, 5u, &meta, &plan) == EMBMODBUS_FRAME_ERROR);
    pdu[0] = 0u;
    CHECK(embmodbus_pdu_prepare(pdu, 5u, &meta, &plan) == EMBMODBUS_FRAME_ERROR);
    pdu[0] = 0x41u;
    expect_exception(pdu, 1u, 1u);
    CHECK(!embmodbus_regs_set(NULL, 0u, 0u));
    CHECK(!embmodbus_regs_get(NULL, 0u, NULL));
}

/* Exercise exact-sized input allocations, all FC bytes and PDU lengths. */
static void test_malformed_matrix(void)
{
    const embmodbus_request_t meta = {.mode = EMBMODBUS_MBAP, .unit_id = 0xFFu};
    uint32_t rng = UINT32_C(0xFEDA9821);
    for (size_t n = 0u; n <= 254u; ++n) {
        uint8_t *pdu = malloc(n == 0u ? 1u : n);
        CHECK(pdu != NULL);
        for (unsigned int fc = 0u; fc <= 255u; ++fc) {
            pdu[0] = (uint8_t)fc;
            for (size_t j = 1u; j < n; ++j) {
                rng = rng * UINT32_C(1664525) + UINT32_C(1013904223);
                pdu[j] = (uint8_t)(rng >> 24u);
            }
            fake_t f = {0};
            const embmodbus_model_t model = {&f, read_model, write_model};
            embmodbus_pdu_plan_t plan;
            const embmodbus_status_t st = embmodbus_pdu_prepare(pdu, n, &meta, &plan);
            if (n == 0u || n > EMBMODBUS_PDU_MAX || fc == 0u || fc >= 128u) {
                CHECK(st == EMBMODBUS_FRAME_ERROR);
                continue;
            }
            CHECK(st == EMBMODBUS_OK && plan.required >= 2u && plan.required <= EMBMODBUS_PDU_MAX);
            uint8_t *out = malloc(plan.required);
            CHECK(out != NULL);
            memset(out, 0xAA, plan.required);
            embmodbus_pdu_response_t response = {out, plan.required, 0u};
            CHECK(embmodbus_pdu_execute(&plan, &model, &response) == EMBMODBUS_OK);
            CHECK(response.used >= 2u && response.used <= plan.required);
            if (plan.exception != 0u) {
                CHECK(f.reads == 0u && f.writes == 0u);
                CHECK(response.used == 2u && out[1] == plan.exception);
            } else {
                CHECK(f.reads + f.writes == 1u);
            }
            free(out);
        }
        free(pdu);
    }
}

/* Exercise argument guards without fabricating a prepared plan or context. */
static void test_guard_paths(void)
{
    const uint8_t read[] = {3u, 0u, 0u, 0u, 1u};
    const uint8_t write[] = {6u, 0u, 0u, 0x12u, 0x34u};
    const uint8_t short_multi[] = {0x10u, 0u, 0u, 0u, 2u, 4u, 0u, 1u};
    const embmodbus_request_t meta = {.mode = EMBMODBUS_MBAP, .unit_id = 1u};
    const embmodbus_request_t invalid_meta[] = {
        {.mode = (embmodbus_mode_t)99},
        {.mode = EMBMODBUS_RTU, .unit_id = 248u},
        {.mode = EMBMODBUS_RTU, .unit_id = 0u},
        {.mode = EMBMODBUS_RTU, .unit_id = 1u, .broadcast = true},
        {.mode = EMBMODBUS_MBAP, .broadcast = true}
    };
    embmodbus_pdu_plan_t plan;
    CHECK(embmodbus_pdu_prepare(read, sizeof read, NULL, &plan) == EMBMODBUS_INVALID_ARGUMENT);
    CHECK(embmodbus_pdu_prepare(read, sizeof read, &meta, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    for (size_t i = 0u; i < sizeof invalid_meta / sizeof invalid_meta[0]; ++i) {
        CHECK(embmodbus_pdu_prepare(read, sizeof read, &invalid_meta[i], &plan) ==
              EMBMODBUS_INVALID_ARGUMENT);
    }
    const embmodbus_model_t no_model = {0};
    uint8_t buf[8] = {0};
    embmodbus_pdu_response_t response = {buf, sizeof buf, 0u};
    CHECK(embmodbus_pdu_prepare(read, sizeof read, &meta, &plan) == EMBMODBUS_OK);
    CHECK(embmodbus_pdu_execute(NULL, &no_model, &response) == EMBMODBUS_INVALID_ARGUMENT);
    CHECK(embmodbus_pdu_execute(&plan, NULL, &response) == EMBMODBUS_INVALID_ARGUMENT);
    CHECK(embmodbus_pdu_execute(&plan, &no_model, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    embmodbus_pdu_response_t absent = {NULL, sizeof buf, 0u};
    CHECK(embmodbus_pdu_execute(&plan, &no_model, &absent) == EMBMODBUS_INVALID_ARGUMENT);
    CHECK(embmodbus_pdu_execute(&plan, &no_model, &response) == EMBMODBUS_OK);
    CHECK(response.used == 2u && buf[0] == 0x83u &&
          buf[1] == (EMBMODBUS_CFG_ENABLE_FC03 ? 4u : 1u));
    CHECK(embmodbus_pdu_prepare(write, sizeof write, &meta, &plan) == EMBMODBUS_OK);
    CHECK(embmodbus_pdu_execute(&plan, &no_model, &response) == EMBMODBUS_OK);
    CHECK(response.used == 2u && buf[0] == 0x86u &&
          buf[1] == (EMBMODBUS_CFG_ENABLE_FC06 ? 4u : 1u));
    expect_exception(short_multi, sizeof short_multi, EMBMODBUS_CFG_ENABLE_FC16 ? 3u : 1u);

    uint8_t bytes[2] = {0xa5u, 0x5au};
    uint16_t value = 0x5678u;
    embmodbus_regs_out_t out = {NULL, 1u};
    embmodbus_regs_in_t in = {NULL, 1u};
    CHECK(!embmodbus_regs_set(&out, 0u, 1u));
    CHECK(!embmodbus_regs_get(&in, 0u, &value));
    out = (embmodbus_regs_out_t){bytes, EMBMODBUS_READ_MAX + 1u};
    in = (embmodbus_regs_in_t){bytes, EMBMODBUS_WRITE_MAX + 1u};
    CHECK(!embmodbus_regs_set(&out, 0u, 1u));
    CHECK(!embmodbus_regs_get(&in, 0u, &value));
    in.quantity = 1u;
    CHECK(!embmodbus_regs_get(&in, 0u, NULL));
    CHECK(value == 0x5678u && bytes[0] == 0xa5u && bytes[1] == 0x5au);
}

int main(void)
{
#if EMBMODBUS_CFG_ENABLE_RTU
    test_crc();
#endif
    test_read(3u, EMBMODBUS_CFG_ENABLE_FC03 != 0);
    test_read(4u, EMBMODBUS_CFG_ENABLE_FC04 != 0);
    test_write(6u, EMBMODBUS_CFG_ENABLE_FC06 != 0);
    test_write(0x10u, EMBMODBUS_CFG_ENABLE_FC16 != 0);
    test_invalid();
    test_guard_paths();
    test_malformed_matrix();
    puts("Phase 2 protocol tests passed");
    return EXIT_SUCCESS;
}
