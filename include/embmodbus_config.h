/** @file embmodbus_config.h
 * @brief Build-wide configuration; use identical settings in all translation units.
 */
#ifndef EMBMODBUS_CONFIG_H
#define EMBMODBUS_CONFIG_H

/** @brief Bitwise CRC backend; no lookup table.
 */
#define EMBMODBUS_CRC_BITWISE 0
/** @brief Nibble CRC backend; 32-byte lookup table.
 */
#define EMBMODBUS_CRC_NIBBLE  1
/** @brief Byte CRC backend; 512-byte lookup table.
 */
#define EMBMODBUS_CRC_BYTE    2

#ifndef EMBMODBUS_CFG_ENABLE_RTU
/** @brief Enable RTU framing and CRC support (0 or 1).
 */
#define EMBMODBUS_CFG_ENABLE_RTU 1
#endif
#ifndef EMBMODBUS_CFG_ENABLE_MBAP
/** @brief Enable MBAP stream framing (0 or 1).
 */
#define EMBMODBUS_CFG_ENABLE_MBAP 1
#endif
#ifndef EMBMODBUS_CFG_ENABLE_TCP
/** @brief Enable the optional TCP adapter (0 or 1); requires MBAP.
 */
#define EMBMODBUS_CFG_ENABLE_TCP 1
#endif
#ifndef EMBMODBUS_CFG_CRC_MODE
/** @brief Select one CRC backend; the default is EMBMODBUS_CRC_BITWISE.
 */
#define EMBMODBUS_CFG_CRC_MODE EMBMODBUS_CRC_BITWISE
#endif
#ifndef EMBMODBUS_CFG_ENABLE_FC03
/** @brief Enable server FC03 (Read Holding Registers; 0 or 1).
 */
#define EMBMODBUS_CFG_ENABLE_FC03 1
#endif
#ifndef EMBMODBUS_CFG_ENABLE_FC04
/** @brief Enable server FC04 (Read Input Registers; 0 or 1).
 */
#define EMBMODBUS_CFG_ENABLE_FC04 1
#endif
#ifndef EMBMODBUS_CFG_ENABLE_FC06
/** @brief Enable server FC06 (Write Single Register; 0 or 1).
 */
#define EMBMODBUS_CFG_ENABLE_FC06 1
#endif
#ifndef EMBMODBUS_CFG_ENABLE_FC16
/** @brief Enable server FC16 (Write Multiple Registers; 0 or 1).
 */
#define EMBMODBUS_CFG_ENABLE_FC16 1
#endif
#ifndef EMBMODBUS_CFG_ENABLE_DIAGNOSTICS
/** @brief Include per-instance diagnostics and the diagnostic API (0 or 1). Changes context layout.
 */
#define EMBMODBUS_CFG_ENABLE_DIAGNOSTICS 1
#endif

/** @brief Internal compile-time check for a Boolean feature switch.
 * @param x Feature switch value.
 * @return True for zero or one.
 */
#define EMBMODBUS_CFG_IS_BOOL(x) (((x) == 0) || ((x) == 1))
#if !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_RTU) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_MBAP) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_TCP) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_FC03) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_FC04) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_FC06) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_FC16) || \
    !EMBMODBUS_CFG_IS_BOOL(EMBMODBUS_CFG_ENABLE_DIAGNOSTICS)
#error "Feature switches must be 0 or 1"
#endif
#undef EMBMODBUS_CFG_IS_BOOL
#if !EMBMODBUS_CFG_ENABLE_RTU && !EMBMODBUS_CFG_ENABLE_MBAP
#error "Enable at least one framer"
#endif
#if EMBMODBUS_CFG_ENABLE_TCP && !EMBMODBUS_CFG_ENABLE_MBAP
#error "TCP requires MBAP"
#endif
#if EMBMODBUS_CFG_CRC_MODE != EMBMODBUS_CRC_BITWISE && \
    EMBMODBUS_CFG_CRC_MODE != EMBMODBUS_CRC_NIBBLE && \
    EMBMODBUS_CFG_CRC_MODE != EMBMODBUS_CRC_BYTE
#error "Unsupported CRC mode"
#endif
#endif
