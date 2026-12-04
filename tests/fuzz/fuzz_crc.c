/** @file fuzz_crc.c
 * @brief Differential CRC16/MODBUS and incremental-update fuzz target.
 */
#include "embmodbus_internal.h"
#include <stdlib.h>

/* Reverse bits for a non-reflected MSB-first reference (polynomial 0x8005). */
static uint16_t reverse16(uint16_t x)
{
    uint16_t y = 0u;
    for (unsigned int i = 0u; i < 16u; ++i) {
        y = (uint16_t)(((uint32_t)y << 1u) | (x & 1u));
        x = (uint16_t)(x >> 1u);
    }
    return y;
}

/* Independent polynomial division; no production CRC or lookup table. */
static uint16_t reference(uint16_t seed, const uint8_t *bytes, size_t length)
{
    uint16_t r = reverse16(seed);
    for (size_t i = 0u; i < length; ++i) {
        for (unsigned int b = 0u; b < 8u; ++b) {
            const bool top = ((((uint32_t)r >> 15u) ^
                               ((uint32_t)bytes[i] >> b)) & 1u) != 0u;
            r = (uint16_t)((uint32_t)r << 1u);
            if (top) {
                r = (uint16_t)(r ^ UINT16_C(0x8005));
            }
        }
    }
    return reverse16(r);
}

/* Never compile out behavioral checks, even in an optimized fuzz build. */
static void require(bool condition)
{
    if (!condition) {
        abort();
    }
}

/* Two big-endian seed bytes followed by zero to 256 payload bytes. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2u || size > 258u) {
        return 0;
    }
    const uint16_t seed = (uint16_t)(((uint32_t)data[0] << 8u) | data[1]);
    const uint8_t *const payload = data + 2u;
    const size_t length = size - 2u;
    const uint16_t actual = embmodbus_crc_update(seed, payload, length);
    require(actual == reference(seed, payload, length));
    require(embmodbus_crc_update(seed, NULL, 0u) == seed);

    /* A data-dependent split plus the two endpoint splits. */
    const size_t cuts[] = {0u, (size_t)seed % (length + 1u), length};
    for (size_t i = 0u; i < sizeof cuts / sizeof cuts[0]; ++i) {
        const size_t cut = cuts[i];
        const uint16_t prefix = embmodbus_crc_update(seed, payload, cut);
        require(embmodbus_crc_update(prefix, payload + cut, length - cut) == actual);
    }

    /* Reflected CRC with low-byte-first wire representation has zero residue. */
    const uint8_t crc_wire[] = {(uint8_t)actual, (uint8_t)(actual >> 8u)};
    require(embmodbus_crc_update(actual, crc_wire, sizeof crc_wire) == 0u);
    return 0;
}
