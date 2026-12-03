/** @file test_tcp.c @brief Independent wire-format client over IPv4 loopback. */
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

typedef struct {
    embmodbus_tcp_port_t port;
    uint8_t rx[260], tx[260];
    unsigned writes;
    uint16_t value;
    int client;
} fixture_t;

/* Socket setup is test-only; the library accepts established sockets. */
static void open_link(fixture_t *f)
{
    const int listener=socket(AF_INET,SOCK_STREAM,0);
    assert(listener>=0);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=0,.sin_addr={htonl(INADDR_LOOPBACK)}};
    assert(bind(listener,(const struct sockaddr *)&addr,(socklen_t)sizeof addr)==0);
    assert(listen(listener,1)==0);
    socklen_t len=(socklen_t)sizeof addr;
    assert(getsockname(listener,(struct sockaddr *)&addr,&len)==0);
    f->client=socket(AF_INET,SOCK_STREAM,0);
    assert(f->client>=0);
    assert(connect(f->client,(const struct sockaddr *)&addr,len)==0);
    const int fd=accept(listener,NULL,NULL);
    assert(fd>=0);
    assert(close(listener)==0);
    f->port.fd=fd;
}
static embmodbus_model_result_t read_regs(void *user,const embmodbus_request_t *r,
    embmodbus_regs_out_t *out)
{
    fixture_t *f=user;
    for(uint16_t i=0u;i<r->quantity;++i) assert(embmodbus_regs_set(out,i,f->value));
    return EMBMODBUS_MODEL_OK;
}
static embmodbus_model_result_t write_regs(void *user,const embmodbus_request_t *r,
    const embmodbus_regs_in_t *in)
{
    fixture_t *f=user;
    assert(!r->broadcast);
    assert(embmodbus_regs_get(in,0u,&f->value));
    ++f->writes;
    return EMBMODBUS_MODEL_OK;
}
/* Attach another connection without clearing caller-owned buffers. */
static void attach_link(fixture_t *f)
{
    open_link(f);
    const embmodbus_config_t cfg={.mode=EMBMODBUS_MBAP,.rx=f->rx,.rx_capacity=sizeof f->rx,
        .mbap_timeout_us=1000000u,.model={f,read_regs,write_regs}};
    const embmodbus_tx_t tx={f->tx,sizeof f->tx,NULL};
    assert(embmodbus_tcp_attach(&f->port,f->port.fd,&cfg,&tx)==EMBMODBUS_OK);
}
static void init(fixture_t *f)
{
    *f=(fixture_t){0};
    f->value=0x4567u;
    attach_link(f);
}
static void close_link(fixture_t *f)
{
    embmodbus_tcp_close(&f->port);
    assert(close(f->client)==0);
}
/* Test harness pumps nonblocking service and collects independent raw bytes. */
static void pump(fixture_t *f,uint8_t *response,size_t n)
{
    size_t used=0u;
    for(unsigned i=0u;i<100000u && used<n;++i) {
        const embmodbus_status_t s=embmodbus_tcp_service(&f->port,i);
        assert(s==EMBMODBUS_OK || s==EMBMODBUS_WAIT);
        const ssize_t got=recv(f->client,response+used,n-used,MSG_DONTWAIT);
        if(got<0) { assert(errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR); }
        else { assert(got>0); used+=(size_t)got; }
    }
    assert(used==n);
}
static void send_exact(int fd,const uint8_t *data,size_t n)
{
    assert(send(fd,data,n,MSG_NOSIGNAL)==(ssize_t)n);
}
static void transactions(void)
{
    fixture_t a,b; init(&a); init(&b);
    const uint8_t write[]={0,7,0,0,0,6,0,6,0,0,0x12,0x34};
    const uint8_t read[]={0,7,0,0,0,6,0xFF,3,0,0,0,125};
    uint8_t both[24]; memcpy(both,write,12u); memcpy(both+12u,read,12u); both[13]=8u;
    send_exact(a.client,both,3u);
    assert(embmodbus_tcp_service(&a.port,0u)==EMBMODBUS_OK);
    assert(a.writes==0u);
    send_exact(a.client,both+3u,21u);
    send_exact(b.client,read,sizeof read);
    uint8_t out[271];
#if EMBMODBUS_CFG_ENABLE_FC03
    const size_t read_size=259u;
#else
    const size_t read_size=9u;
#endif
#if EMBMODBUS_CFG_ENABLE_FC06
    const size_t write_size=12u;
#else
    const size_t write_size=9u;
#endif
    pump(&b,out,read_size);
    assert(out[0]==0u && out[1]==7u && out[6]==0xFFu);
#if EMBMODBUS_CFG_ENABLE_FC03
    assert(out[5]==253u && out[7]==3u && out[8]==250u);
    for(size_t i=9u;i<read_size;i+=2u) assert(out[i]==0x45u && out[i+1u]==0x67u);
#else
    assert(out[7]==0x83u && out[8]==1u);
#endif
    pump(&a,out,write_size+read_size);
#if EMBMODBUS_CFG_ENABLE_FC06
    assert(memcmp(out,write,sizeof write)==0 && a.writes==1u);
#else
    assert(out[7]==0x86u && out[8]==1u && a.writes==0u);
#endif
    assert(b.writes==0u && b.value==0x4567u);
    const uint8_t *r=out+write_size;
    assert(r[1]==8u && r[6]==0xFFu);
#if EMBMODBUS_CFG_ENABLE_FC03
    for(size_t i=9u;i<read_size;i+=2u) assert(r[i]==(uint8_t)(a.value>>8u) && r[i+1u]==(uint8_t)a.value);
#else
    assert(r[7]==0x83u && r[8]==1u);
#endif
    close_link(&a); close_link(&b);
}
static void malformed_and_eof(void)
{
    fixture_t f; init(&f);
    const uint8_t bad[]={0,1,0,1,0,6,1,6,0,0,0x12,0x34};
    send_exact(f.client,bad,sizeof bad);
    embmodbus_status_t s=EMBMODBUS_OK;
    for(unsigned i=0u;i<100000u && s==EMBMODBUS_OK;++i) s=embmodbus_tcp_service(&f.port,i);
    assert(s==EMBMODBUS_FRAME_ERROR && f.port.fd==-1 && f.writes==0u);
    close_link(&f);
    init(&f);
    assert(close(f.client)==0);
    s=EMBMODBUS_OK;
    for(unsigned i=0u;i<100000u && s==EMBMODBUS_OK;++i) s=embmodbus_tcp_service(&f.port,i);
    assert(s==EMBMODBUS_SESSION_LOST && f.port.fd==-1);
}
/* Close with a queued response and reconnect using the same port and buffers. */
static void reconnect_on_wire(void)
{
    fixture_t f;
    init(&f);
    const uint8_t old[] = {0, 7, 0, 0, 0, 6, 1, 6, 0, 0, 0x12, 0x34};
    const uint8_t fresh[] = {0, 7, 0, 0, 0, 6, 2, 6, 0, 0, 0x56, 0x78};
    uint8_t both[24];
    memcpy(both, old, sizeof old);
    memcpy(both + sizeof old, old, sizeof old);
    send_exact(f.client, both, sizeof both);
    /* Stop before any send: the first response is still owned by the port. */
    for (uint32_t i = 0u; i < 100000u && f.port.tx_length == 0u; ++i) {
        assert(embmodbus_tcp_service(&f.port, i) == EMBMODBUS_OK);
    }
    assert(f.port.tx_length != 0u && f.port.tx_offset == 0u);
    const unsigned enabled = (unsigned)EMBMODBUS_CFG_ENABLE_FC06;
    assert(f.writes == enabled);
    close_link(&f);
    attach_link(&f);
    assert(f.port.tx_length == 0u && f.port.rx_length == 0u);
    uint8_t out[12];
    assert(embmodbus_tcp_service(&f.port, 0u) == EMBMODBUS_OK);
    assert(recv(f.client, out, sizeof out, MSG_DONTWAIT) < 0);
    assert(errno == EAGAIN || errno == EWOULDBLOCK);
    assert(f.writes == enabled);
    send_exact(f.client, fresh, sizeof fresh);
    pump(&f, out, enabled != 0u ? sizeof fresh : 9u);
    const uint8_t exception[] = {0, 7, 0, 0, 0, 3, 2, 0x86, 1};
    assert(memcmp(out, enabled != 0u ? fresh : exception, enabled != 0u ? sizeof fresh : sizeof exception) == 0);
    assert(f.writes == 2u * enabled);
    assert(f.value == (enabled != 0u ? 0x5678u : 0x4567u));
    assert(embmodbus_tcp_service(&f.port, 100000u) == EMBMODBUS_OK);
    assert(recv(f.client, out, sizeof out, MSG_DONTWAIT) < 0);
    assert(errno == EAGAIN || errno == EWOULDBLOCK);
    close_link(&f);
}
int main(void)
{
    transactions(); malformed_and_eof(); reconnect_on_wire();
    puts("TCP loopback PASS"); return 0;
}
