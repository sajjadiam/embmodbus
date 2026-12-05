/** @file interop_client.c
 * @brief Independent libmodbus client, no embmodbus headers or encoders.
 */
#include <modbus.h>
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void transactions(modbus_t *ctx)
{
    uint16_t values[125], expected[123];
    for (unsigned i = 0u; i < 123u; ++i)
        expected[i] = (uint16_t)(UINT32_C(0x8000) + i * UINT32_C(257));
    assert(modbus_write_registers(ctx, 10, 123, expected) == 123);
    assert(modbus_read_registers(ctx, 10, 125, values) == 125);
    assert(memcmp(values, expected, sizeof expected) == 0);
    assert(values[123] == 0u && values[124] == 0u);
    assert(modbus_write_register(ctx, 255, 0xffff) == 1);
    assert(modbus_read_registers(ctx, 255, 1, values) == 1 && values[0] == 0xffffu);
    assert(modbus_read_input_registers(ctx, 0, 125, values) == 125);
    for (unsigned i = 0u; i < 125u; ++i)
        assert(values[i] == (uint16_t)(i ^ 0xa55au));
    errno = 0;
    assert(modbus_read_registers(ctx, 255, 2, values) == -1 && errno == EMBXILADD);
    errno = 0;
    assert(modbus_write_registers(ctx, 255, 2, expected) == -1 && errno == EMBXILADD);
    assert(modbus_read_registers(ctx, 255, 1, values) == 1 && values[0] == 0xffffu);
    puts("LIBMODBUS_TRANSACTIONS_PASS");
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    const bool tcp = strcmp(argv[1], "tcp") == 0;
    modbus_t *ctx = tcp ? modbus_new_tcp("127.0.0.1", atoi(argv[2])) :
        modbus_new_rtu(argv[2], 19200, 'N', 8, 1);
    assert(ctx != NULL);
    assert(modbus_set_slave(ctx, 1) == 0);
    assert(modbus_set_response_timeout(ctx, 2, 0) == 0);
    assert(modbus_connect(ctx) == 0);
    transactions(ctx);
    if (tcp) {
        modbus_close(ctx);
        assert(modbus_connect(ctx) == 0);
        uint16_t value = 0;
        assert(modbus_set_slave(ctx, 0) == 0);
        assert(modbus_read_registers(ctx, 255, 1, &value) == 1 && value == 0xffffu);
        assert(modbus_set_slave(ctx, 255) == 0);
        assert(modbus_read_registers(ctx, 255, 1, &value) == 1 && value == 0xffffu);
        puts("LIBMODBUS_RECONNECT_PASS");
    }
    modbus_close(ctx);
    modbus_free(ctx);
    return 0;
}
