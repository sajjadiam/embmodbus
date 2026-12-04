/** @file test_rtu_port.c
 * @brief Deterministic host tests of the reference board adapter.
 */
#include "embmodbus_rtu_port.h"
#include "embmodbus_internal.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

#if EMBMODBUS_CFG_ENABLE_RTU
typedef struct {
    embmodbus_port_t port;
    uint8_t rx[EMBMODBUS_RTU_ADU_MAX];
    uint8_t tx[EMBMODBUS_RTU_ADU_MAX];
    uint16_t events[16];
    uint8_t snapshot[EMBMODBUS_RTU_ADU_MAX];
    const uint8_t *owned;
    size_t used;
    unsigned starts;
    unsigned writes;
    unsigned locks;
    unsigned overflow_after_unlocks;
    bool fail_start;
    bool inject_during_write;
    embmodbus_status_t completion;
} fixture_t;

/* Single-thread fake of IRQ save/restore; verify lock pairing. */
static uintptr_t lock(void *user)
{
    fixture_t *f = user;
    assert(f->locks == 0u);
    ++f->locks;
    return 17u;
}

/* Verify the supplied saved interrupt state. */
static void unlock(void *user, uintptr_t key)
{
    fixture_t *f = user;
    assert(key == 17u && f->locks == 1u);
    --f->locks;
    if (f->overflow_after_unlocks != 0u && --f->overflow_after_unlocks == 0u) {
        for (size_t i = 0u; i < sizeof f->events / sizeof f->events[0]; ++i) {
            assert(embmodbus_port_rx_event(&f->port, 0x55u));
        }
        assert(!embmodbus_port_rx_event(&f->port, 0x55u));
    }
}

/* Mock claim and DMA acceptance; retain the exact borrowed pointer. */
static bool start(void *user, const uint8_t *data, size_t length)
{
    fixture_t *f = user;
    assert(f->locks == 1u && f->owned == NULL);
    if (f->fail_start) {
        return false;
    }
    assert(length <= sizeof f->snapshot && data == f->tx);
    assert(embmodbus_crc_update(EMBMODBUS_CRC_INIT, data, length) == 0u);
    f->owned = data;
    f->used = length;
    memcpy(f->snapshot, data, length);
    ++f->starts;
    return true;
}

/* Check immutability during DMA and physical transmission. */
static embmodbus_status_t poll(void *user)
{
    fixture_t *f = user;
    assert(f->owned != NULL && f->locks == 0u);
    assert(memcmp(f->owned, f->snapshot, f->used) == 0);
    if (f->completion == EMBMODBUS_OK || f->completion == EMBMODBUS_TRANSPORT_FAULT) {
        f->owned = NULL;
    }
    return f->completion;
}

/* Inject a receive event during application commit to exercise publish fencing. */
static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fixture_t *f = user;
    uint16_t value;
    assert(f->locks == 0u && r->quantity == 1u);
    assert(embmodbus_regs_get(in, 0u, &value) && value == 0x1234u);
    ++f->writes;
    if (f->inject_during_write) {
        assert(embmodbus_port_rx_event(&f->port, 0x55u));
    }
    return EMBMODBUS_MODEL_OK;
}

/* Initialize caller memory, then publish the initial idle event. */
static void init(fixture_t *f)
{
    memset(f, 0, sizeof *f);
    f->completion = EMBMODBUS_WAIT;
    const embmodbus_port_config_t cfg = {
        .unit_id = 1u, .rx = f->rx, .rx_capacity = sizeof f->rx,
        .tx = f->tx, .tx_capacity = sizeof f->tx,
        .events = f->events, .event_capacity = sizeof f->events / sizeof f->events[0],
        .model = {f, NULL, write_regs}, .board = f,
        .lock = lock, .unlock = unlock, .tx_start = start, .tx_poll = poll
    };
    assert(embmodbus_port_init(&f->port, &cfg) == EMBMODBUS_OK);
    assert(embmodbus_port_rx_event(&f->port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f->port, 0u, 1u) == EMBMODBUS_OK);
}

/* Enqueue a valid write ADU with ordered timing events. */
static void queue_write(fixture_t *f, uint8_t unit)
{
    uint8_t adu[] = {unit, 6u, 0u, 0u, 0x12u, 0x34u, 0u, 0u};
    const uint16_t crc = embmodbus_crc_update(EMBMODBUS_CRC_INIT, adu, 6u);
    adu[6] = (uint8_t)crc;
    adu[7] = (uint8_t)(crc >> 8u);
    for (size_t i = 0u; i < sizeof adu; ++i) {
        assert(embmodbus_port_rx_event(&f->port, adu[i]));
    }
    assert(embmodbus_port_rx_event(&f->port, EMBMODBUS_PORT_GAP15));
    assert(embmodbus_port_rx_event(&f->port, EMBMODBUS_PORT_GAP35));
}

/* Expected callback count for the selected feature configuration. */
static unsigned enabled_writes(void)
{
    return EMBMODBUS_CFG_ENABLE_FC06 ? 1u : 0u;
}

/* Budget, ring wrap, no overwrite, wire completion and reset fencing. */
static void test_lifetime(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, UINT32_MAX, 3u) == EMBMODBUS_OK);
    assert(f.starts == 0u && f.writes == 0u);
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    assert(f.used == (enabled_writes() != 0u ? 8u : 5u));
    queue_write(&f, 1u); /* Old RX queued before the producer is fenced. */
    assert(embmodbus_port_reset(&f.port) == EMBMODBUS_WAIT);
    /* DMA complete alone is deliberately modeled as WAIT, not wire TC. */
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_WAIT);
    assert(embmodbus_port_service(&f.port, 3u, 16u) == EMBMODBUS_WAIT);
    assert(f.owned != NULL && f.starts == 1u);
    f.completion = EMBMODBUS_OK;
    assert(embmodbus_port_service(&f.port, 4u, 16u) == EMBMODBUS_OK);
    assert(f.owned == NULL);
    assert(f.starts == 1u && f.writes == enabled_writes());
    assert(embmodbus_port_service(&f.port, 4u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    assert(embmodbus_port_reset(&f.port) == EMBMODBUS_OK);
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 4u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 5u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 2u && f.writes == 2u * enabled_writes());
    f.completion = EMBMODBUS_TRANSPORT_FAULT;
    assert(embmodbus_port_service(&f.port, 6u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.owned == NULL);
    assert(embmodbus_port_service(&f.port, 7u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(embmodbus_port_reset(&f.port) == EMBMODBUS_OK);
    assert(embmodbus_port_service(&f.port, 8u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 2u);
}

/* Overflow is latched and the truncated receive epoch is never executed. */
static void test_overflow(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 1u);
    for (size_t i = 0u; i < 6u; ++i) {
        assert(embmodbus_port_rx_event(&f.port, 0u));
    }
    assert(!embmodbus_port_rx_event(&f.port, 0u));
    assert(!embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_FRAME_ERROR);
    assert(f.starts == 0u && f.writes == 0u);
    queue_write(&f, 1u); /* No initial gap: discarded until this frame ends. */
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 0u && f.writes == 0u);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
}

/* No stale response if later RX activity invalidates the response window. */
static void test_late_activity(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 1u);
    assert(embmodbus_port_rx_event(&f.port, 0x55u));
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.starts == 0u && f.writes == 0u);
    assert(embmodbus_port_reset(&f.port) == EMBMODBUS_OK);
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_OK);
    f.fail_start = true;
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.starts == 0u && f.writes == enabled_writes());
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.writes == enabled_writes());
}

/* Broadcast does not take TX ownership; data-model reentry is not required. */
static void test_broadcast_and_race(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 0u);
    assert(embmodbus_port_rx_event(&f.port, 0x55u));
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 0u && f.writes == enabled_writes());
    assert(embmodbus_port_reset(&f.port) == EMBMODBUS_OK);
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC06
    f.inject_during_write = true;
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.starts == 0u && f.writes == 2u);
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.writes == 2u);
#endif
}

/* Unrecognized completion status cannot release potentially DMA-owned bytes. */
static void test_invalid_completion(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_OK);
    f.completion = EMBMODBUS_INVALID_STATE;
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.owned != NULL && embmodbus_port_reset(&f.port) == EMBMODBUS_WAIT);
    f.completion = EMBMODBUS_TRANSPORT_FAULT;
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.owned == NULL && embmodbus_port_reset(&f.port) == EMBMODBUS_OK);
}
/* Reject invalid configuration before touching hardware or caller storage. */
static void test_port_guards(void)
{
    fixture_t f;
    init(&f);
    const embmodbus_port_config_t valid = f.port.cfg;
    embmodbus_port_t fresh = {0};
    assert(embmodbus_port_init(NULL, &valid) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_port_init(&fresh, NULL) == EMBMODBUS_INVALID_ARGUMENT);
    for (unsigned i = 0u; i < 13u; ++i) {
        embmodbus_port_config_t bad = valid;
        switch (i) {
        case 0u: bad.rx = NULL; break;
        case 1u: bad.tx = NULL; break;
        case 2u: bad.events = NULL; break;
        case 3u: bad.event_capacity = 0u; break;
        case 4u: bad.event_capacity = SIZE_MAX / sizeof(uint16_t) + 1u; break;
        case 5u: bad.rx_capacity = EMBMODBUS_RTU_ADU_MAX - 1u; break;
        case 6u: bad.tx_capacity = EMBMODBUS_RTU_ADU_MAX - 1u; break;
        case 7u: bad.unit_id = 0u; break;
        case 8u: bad.unit_id = 248u; break;
        case 9u: bad.lock = NULL; break;
        case 10u: bad.unlock = NULL; break;
        case 11u: bad.tx_start = NULL; break;
        default: bad.tx_poll = NULL; break;
        }
        assert(embmodbus_port_init(&fresh, &bad) == EMBMODBUS_INVALID_ARGUMENT);
    }
    assert(!embmodbus_port_rx_event(NULL, 0u));
    assert(!embmodbus_port_rx_event(&fresh, 0u));
    assert(!embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_RX_FAULT + 1u));
    assert(embmodbus_port_service(NULL, 0u, 1u) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_port_service(&f.port, 0u, 0u) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_port_service(&fresh, 0u, 1u) == EMBMODBUS_INVALID_STATE);
    assert(embmodbus_port_reset(NULL) == EMBMODBUS_INVALID_ARGUMENT);
    assert(embmodbus_port_reset(&fresh) == EMBMODBUS_INVALID_STATE);
    assert(f.locks == 0u && f.starts == 0u && f.writes == 0u);
}

/* ISR overflow immediately after the final gap token is popped. */
static void test_overflow_before_admission(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 1u);
    /* One initial overflow check, then ten token pops. */
    f.overflow_after_unlocks = 11u;
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_FRAME_ERROR);
    assert(f.overflow_after_unlocks == 0u && f.starts == 0u && f.writes == 0u);
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_OK);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    f.completion = EMBMODBUS_OK;
    assert(embmodbus_port_service(&f.port, 3u, 16u) == EMBMODBUS_OK);
}

/* A hardware RX fault discards the damaged epoch before admission. */
static void test_uart_fault(void)
{
    fixture_t f;
    init(&f);
    assert(embmodbus_port_rx_event(&f.port, 1u));
    assert(embmodbus_port_rx_event(&f.port, 6u));
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_RX_FAULT));
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_FRAME_ERROR);
    assert(f.starts == 0u && f.writes == 0u);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 0u && f.writes == 0u);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    f.completion = EMBMODBUS_OK;
    assert(embmodbus_port_service(&f.port, 3u, 16u) == EMBMODBUS_OK);
}

/* RX overflow after initial inspection must prevent the next token pop. */
static void test_overflow_before_pop(void)
{
    fixture_t f;
    init(&f);
    f.overflow_after_unlocks = 1u;
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_OK);
    assert(f.overflow_after_unlocks == 0u && f.starts == 0u && f.writes == 0u);
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_FRAME_ERROR);
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_OK);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 3u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    f.completion = EMBMODBUS_OK;
    assert(embmodbus_port_service(&f.port, 4u, 16u) == EMBMODBUS_OK);
}

/* Overflow after pending inspection must prevent unicast reservation. */
static void test_overflow_at_reserve(void)
{
    fixture_t f;
    init(&f);
    queue_write(&f, 1u);
    /* Initial check, ten pops, then the pending overflow check. */
    f.overflow_after_unlocks = 12u;
    assert(embmodbus_port_service(&f.port, 0u, 16u) == EMBMODBUS_TRANSPORT_FAULT);
    assert(f.overflow_after_unlocks == 0u && f.starts == 0u && f.writes == 0u);
    assert(embmodbus_port_reset(&f.port) == EMBMODBUS_OK);
    assert(embmodbus_port_rx_event(&f.port, EMBMODBUS_PORT_GAP35));
    assert(embmodbus_port_service(&f.port, 1u, 16u) == EMBMODBUS_OK);
    queue_write(&f, 1u);
    assert(embmodbus_port_service(&f.port, 2u, 16u) == EMBMODBUS_OK);
    assert(f.starts == 1u && f.writes == enabled_writes());
    f.completion = EMBMODBUS_OK;
    assert(embmodbus_port_service(&f.port, 3u, 16u) == EMBMODBUS_OK);
}

#endif

int main(void)
{
#if EMBMODBUS_CFG_ENABLE_RTU
    test_lifetime();
    test_overflow();
    test_late_activity();
    test_broadcast_and_race();
    test_invalid_completion();
    test_port_guards();
    test_overflow_before_admission();
    test_uart_fault();
    test_overflow_before_pop();
    test_overflow_at_reserve();
    puts("RTU reference port tests passed");
#else
    puts("RTU reference port disabled");
#endif
    return 0;
}
