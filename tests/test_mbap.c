/** @file test_mbap.c @brief Deterministic MBAP server lifecycle tests. */
#include "embmodbus.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#if EMBMODBUS_CFG_ENABLE_MBAP
typedef struct {
    embmodbus_t server;
    uint8_t rx[260], tx[260];
    size_t used;
    unsigned writes, reads, publishes;
    bool wait;
    embmodbus_status_t publish_status;
} fixture_t;
static embmodbus_status_t reserve(void *user, size_t required, embmodbus_tx_t *tx)
{
    fixture_t *f = user;
    assert(required <= sizeof f->tx);
    if (f->wait) return EMBMODBUS_WAIT;
    *tx = (embmodbus_tx_t){f->tx, sizeof f->tx, NULL};
    return EMBMODBUS_OK;
}
static embmodbus_status_t publish(void *user, const embmodbus_tx_t *tx, size_t n)
{
    fixture_t *f = user;
    assert(tx->data == f->tx);
    f->used = n;
    ++f->publishes;
    return f->publish_status;
}
static void abort_tx(void *user, const embmodbus_tx_t *tx)
{
    (void)user; (void)tx;
    assert(false);
}
static embmodbus_model_result_t read_regs(void *user, const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    fixture_t *f = user;
    ++f->reads;
    assert(!r->broadcast && r->mode == EMBMODBUS_MBAP);
    for (uint16_t i = 0u; i < r->quantity; ++i) assert(embmodbus_regs_set(out, i, 0x1234u));
    return EMBMODBUS_MODEL_OK;
}
static embmodbus_model_result_t write_regs(void *user, const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fixture_t *f = user;
    ++f->writes;
    uint16_t value = 0u;
    assert(!r->broadcast && r->mode == EMBMODBUS_MBAP);
    assert(embmodbus_regs_get(in, 0u, &value) && value == 0x1234u);
    return EMBMODBUS_MODEL_OK;
}
static void init(fixture_t *f)
{
    *f = (fixture_t){0};
    const embmodbus_config_t cfg = {.mode=EMBMODBUS_MBAP,.rx=f->rx,.rx_capacity=sizeof f->rx,
        .mbap_timeout_us=100u,.model={f,read_regs,write_regs},.transport={f,reserve,publish,abort_tx}};
    assert(embmodbus_init(&f->server, &cfg) == EMBMODBUS_OK);
}
static const uint8_t write_req[] = {0x12,0x34,0,0,0,6,0,6,0,1,0x12,0x34};
static void expect_write(fixture_t *f)
{
#if EMBMODBUS_CFG_ENABLE_FC06
    assert(f->used == sizeof write_req && memcmp(f->tx,write_req,sizeof write_req)==0);
#else
    const uint8_t ex[]={0x12,0x34,0,0,0,3,0,0x86,1};
    assert(f->used==sizeof ex && memcmp(f->tx,ex,sizeof ex)==0);
#endif
}
static void splits(void)
{
    for (size_t split=0; split<=sizeof write_req; ++split) {
        fixture_t f; init(&f);
        assert(embmodbus_feed(&f.server,write_req,split,10u).consumed==split);
        if(split<sizeof write_req) assert(embmodbus_service(&f.server,11u)==EMBMODBUS_OK && f.publishes==0u);
        assert(embmodbus_feed(&f.server,write_req+split,sizeof write_req-split,12u).consumed==sizeof write_req-split);
        assert(embmodbus_service(&f.server,13u)==EMBMODBUS_OK);
        expect_write(&f);
        assert(f.writes==(unsigned)EMBMODBUS_CFG_ENABLE_FC06);
    }
}
static void flow(void)
{
    fixture_t f; init(&f);
    uint8_t both[24]; memcpy(both,write_req,12u); memcpy(both+12u,write_req,12u); both[12]=0x55u;
    assert(embmodbus_feed(&f.server,both,sizeof both,1u).consumed==12u);
    f.wait=true;
    for(unsigned i=0u;i<10u;++i) {
        assert(embmodbus_service(&f.server,200u+i)==EMBMODBUS_WAIT);
        assert(embmodbus_feed(&f.server,both+12u,12u,200u+i).consumed==0u);
    }
    assert(f.writes==0u && f.publishes==0u);
    f.wait=false;
    assert(embmodbus_service(&f.server,220u)==EMBMODBUS_OK); expect_write(&f);
    assert(embmodbus_feed(&f.server,both+12u,12u,221u).consumed==12u);
    f.publish_status=EMBMODBUS_SESSION_LOST;
    assert(embmodbus_service(&f.server,222u)==EMBMODBUS_SESSION_LOST);
    assert(embmodbus_service(&f.server,223u)==EMBMODBUS_SESSION_LOST);
    assert(f.publishes==2u && f.writes==2u*(unsigned)EMBMODBUS_CFG_ENABLE_FC06);
    assert(embmodbus_reset(&f.server)==EMBMODBUS_OK);
    assert(embmodbus_service(&f.server,224u)==EMBMODBUS_OK);
}
static void invalid(void)
{
    fixture_t f; init(&f);
    const uint8_t bad[][6]={{0,1,0,1,0,6},{0,1,0,0,0,0},{0,1,0,0,0,1},{0,1,0,0,0,255},{0,1,0,0,255,255}};
    for(size_t i=0u;i<sizeof bad/sizeof bad[0];++i) {
        const embmodbus_feed_result_t r=embmodbus_feed(&f.server,bad[i],6u,1u);
        assert(r.status==EMBMODBUS_FRAME_ERROR && r.consumed==6u);
        assert(embmodbus_feed(&f.server,write_req,sizeof write_req,2u).status==EMBMODBUS_SESSION_LOST);
        assert(embmodbus_reset(&f.server)==EMBMODBUS_OK);
    }
    assert(embmodbus_feed(&f.server,write_req,5u,UINT32_MAX-49u).consumed==5u);
    assert(embmodbus_service(&f.server,49u)==EMBMODBUS_OK);
    assert(embmodbus_service(&f.server,50u)==EMBMODBUS_TIMEOUT);
    assert(embmodbus_reset(&f.server)==EMBMODBUS_OK);
    assert(embmodbus_feed(&f.server,write_req,6u,1u).consumed==6u);
    const embmodbus_feed_result_t timeout=embmodbus_feed(&f.server,write_req+6u,6u,101u);
    assert(timeout.status==EMBMODBUS_TIMEOUT && timeout.consumed==0u);
    assert(f.writes==0u && f.publishes==0u);
}
static void limits(void)
{
    fixture_t f; init(&f);
    uint8_t max[260]={0xAB,0xCD,0,0,0,254,0xFF,0x41};
    assert(embmodbus_feed(&f.server,max,sizeof max,1u).consumed==sizeof max);
    assert(embmodbus_service(&f.server,2u)==EMBMODBUS_OK);
    const uint8_t ex[]={0xAB,0xCD,0,0,0,3,0xFF,0xC1,1};
    assert(f.used==sizeof ex && memcmp(f.tx,ex,sizeof ex)==0);
    const uint8_t read[]={1,2,0,0,0,6,0,3,0,0,0,125};
    assert(embmodbus_feed(&f.server,read,sizeof read,3u).consumed==sizeof read);
    assert(embmodbus_service(&f.server,4u)==EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC03
    assert(f.used==259u && f.tx[4]==0u && f.tx[5]==253u && f.tx[8]==250u);
    for(size_t i=9u;i<f.used;i+=2u) assert(f.tx[i]==0x12u && f.tx[i+1u]==0x34u);
#else
    assert(f.used==9u && f.tx[7]==0x83u && f.tx[8]==1u);
#endif
}
static void block_functions(void)
{
    fixture_t f; init(&f);
    uint8_t write[259]={0xFF,0xFE,0,0,0,253,0xFE,0x10,0xFF,0x85,0,123,246};
    for(size_t i=13u;i<sizeof write;i+=2u) {
        write[i]=0x12u; write[i+1u]=0x34u;
    }
    assert(embmodbus_feed(&f.server,write,6u,1u).consumed==6u);
    assert(embmodbus_feed(&f.server,write+6u,sizeof write-6u,2u).consumed==sizeof write-6u);
    assert(embmodbus_service(&f.server,3u)==EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC16
    const uint8_t expected[]={0xFF,0xFE,0,0,0,6,0xFE,0x10,0xFF,0x85,0,123};
    assert(f.used==sizeof expected && memcmp(f.tx,expected,sizeof expected)==0 && f.writes==1u);
#else
    assert(f.used==9u && f.tx[7]==0x90u && f.tx[8]==1u && f.writes==0u);
#endif
    const uint8_t read[]={0x00,0x01,0,0,0,6,0xFE,4,0xFF,0xFF,0,1};
    assert(embmodbus_feed(&f.server,read,sizeof read,4u).consumed==sizeof read);
    assert(embmodbus_service(&f.server,5u)==EMBMODBUS_OK);
#if EMBMODBUS_CFG_ENABLE_FC04
    const uint8_t response[]={0,1,0,0,0,5,0xFE,4,2,0x12,0x34};
    assert(f.used==sizeof response && memcmp(f.tx,response,sizeof response)==0);
#else
    assert(f.used==9u && f.tx[7]==0x84u && f.tx[8]==1u);
#endif
}

/* Invalid configuration and function bytes with valid MBAP framing. */
static void test_api_guards(void)
{
    fixture_t f;
    init(&f);
    const embmodbus_config_t valid = f.server.cfg;
    embmodbus_t fresh = {0};
    for (unsigned i = 0u; i < 4u; ++i) {
        embmodbus_config_t bad = valid;
        switch (i) {
        case 0u: bad.mode = (embmodbus_mode_t)99; break;
        case 1u: bad.rx_capacity = EMBMODBUS_MBAP_ADU_MAX - 1u; break;
        case 2u: bad.mbap_timeout_us = 0u; break;
        default: bad.mbap_timeout_us = UINT32_C(2147483648); break;
        }
        assert(embmodbus_init(&fresh, &bad) == EMBMODBUS_INVALID_ARGUMENT);
    }
#if EMBMODBUS_CFG_ENABLE_RTU
    assert(embmodbus_rtu_event(&f.server, EMBMODBUS_RTU_GAP_35) == EMBMODBUS_INVALID_STATE);
#endif
    uint8_t req[] = {0u, 1u, 0u, 0u, 0u, 2u, 1u, 0u};
    for (unsigned i = 0u; i < 2u; ++i) {
        req[7] = i == 0u ? 0u : 0x80u;
        assert(embmodbus_feed(&f.server, req, sizeof req, i * 2u).consumed == sizeof req);
        assert(embmodbus_service(&f.server, i * 2u + 1u) == EMBMODBUS_FRAME_ERROR);
        assert(f.reads == 0u && f.writes == 0u && f.publishes == 0u);
    }
#if EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
    embmodbus_diag_t d;
    assert(embmodbus_get_diag(&f.server, &d) == EMBMODBUS_OK && d.frame_errors == 2u);
#endif
    assert(embmodbus_feed(&f.server, write_req, sizeof write_req, 5u).consumed == sizeof write_req);
    assert(embmodbus_service(&f.server, 6u) == EMBMODBUS_OK);
    expect_write(&f);
}

#endif
int main(void)
{
#if EMBMODBUS_CFG_ENABLE_MBAP
    splits(); flow(); invalid(); limits(); block_functions(); test_api_guards(); puts("MBAP lifecycle PASS");
#else
    puts("MBAP disabled");
#endif
    return 0;
}
