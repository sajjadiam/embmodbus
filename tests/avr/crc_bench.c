/** @file crc_bench.c
 * @brief Identical CRC workload with an independently checked result.
 */
#include "embmodbus_internal.h"

#ifndef BENCH_LENGTH
#error "BENCH_LENGTH required"
#endif
_Static_assert(BENCH_LENGTH <= 256, "CRC input limit");
#define REPEATS 256u
volatile uint8_t embmodbus_test_result;
static uint8_t data[256];

/* Independent reflected-input, MSB-first polynomial implementation. */
static uint16_t reference(uint16_t seed, const uint8_t *p, size_t n)
{
    uint16_t reg = 0u;
    for (unsigned i = 0u; i < 16u; ++i) {
        reg = (uint16_t)(((uint32_t)reg << 1u) | (seed & 1u));
        seed = (uint16_t)(seed >> 1u);
    }
    for (size_t i = 0u; i < n; ++i) {
        for (unsigned b = 0u; b < 8u; ++b) {
            const bool top = ((((uint32_t)reg >> 15u) ^
                ((uint32_t)p[i] >> b)) & 1u) != 0u;
            reg = (uint16_t)((uint32_t)reg << 1u);
            if (top) reg = (uint16_t)(reg ^ UINT16_C(0x8005));
        }
    }
    uint16_t result = 0u;
    for (unsigned i = 0u; i < 16u; ++i) {
        result = (uint16_t)(((uint32_t)result << 1u) | (reg & 1u));
        reg = (uint16_t)(reg >> 1u);
    }
    return result;
}

int main(void)
{
    for (size_t i = 0u; i < sizeof data; ++i)
        data[i] = (uint8_t)((uint32_t)i * 29u + 7u);
    uint16_t expected = UINT16_MAX;
    for (unsigned i = 0u; i < REPEATS; ++i)
        expected = reference(expected, data, BENCH_LENGTH);

    uint16_t crc = UINT16_MAX;
    embmodbus_test_result = 0x55u;
    for (unsigned i = 0u; i < REPEATS; ++i)
        crc = embmodbus_crc_update(crc, data, BENCH_LENGTH);
    embmodbus_test_result = crc == expected ? 0xa5u : 0xe1u;
    for (;;) { }
}
