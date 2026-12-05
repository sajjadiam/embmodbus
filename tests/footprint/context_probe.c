/** @file context_probe.c
 * @brief Link-independent sizeof probes; never linked into the library.
 */
#include "embmodbus.h"
#include "embmodbus_rtu_port.h"
#include "embmodbus_internal.h"

uint8_t probe_core[sizeof(embmodbus_t)];
uint8_t probe_config[sizeof(embmodbus_config_t)];
uint8_t probe_plan[sizeof(embmodbus_pdu_plan_t)];
uint8_t probe_diag[sizeof(embmodbus_diag_t)];
#if EMBMODBUS_CFG_ENABLE_RTU
uint8_t probe_port[sizeof(embmodbus_port_t)];
#endif
