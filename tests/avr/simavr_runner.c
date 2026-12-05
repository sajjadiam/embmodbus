/** @file simavr_runner.c
 * @brief Host-only supervisor of an explicit AVR test mailbox.
 */
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "sim_avr.h"
#include "sim_elf.h"

static bool parse(const char *text, uint64_t *value)
{
    char *end = NULL;
    errno = 0;
    if (*text == '-' || *text == '\0') return false;
    const unsigned long long parsed = strtoull(text, &end, 0);
    if (errno != 0 || end == text || *end != '\0') return false;
    *value = (uint64_t)parsed;
    return true;
}

int main(int argc, char **argv)
{
    uint64_t addr = 0, budget = 0;
    if (argc != 4 || !parse(argv[2], &addr) || !parse(argv[3], &budget) ||
        addr < 0x200u || addr > UINT16_MAX || budget == 0) {
        fprintf(stderr, "usage: %s ELF SRAM_ADDRESS MAX_CYCLES\n", argv[0]);
        return 2;
    }
    elf_firmware_t firmware = {0};
    if (elf_read_firmware(argv[1], &firmware) != 0) return 2;
    avr_t *avr = avr_make_mcu_by_name("atmega2560");
    if (avr == NULL || avr_init(avr) != 0) return 2;
    if (addr > avr->ramend) {
        fprintf(stderr, "Mailbox outside SRAM\n");
        avr_terminate(avr);
        return 2;
    }
    avr->frequency = 16000000u;
    avr_load_firmware(avr, &firmware);
    bool started = false;
    uint64_t start_cycle = 0;
    int result = 4;
    while ((uint64_t)avr->cycle < budget) {
        const int state = avr_run(avr);
        const uint8_t marker = avr->data[(size_t)addr];
        if (state == cpu_Crashed || state == cpu_Done || state == cpu_Stopped) {
            fprintf(stderr, "AVR_CPU_STOP state=%d\n", state);
            result = 5;
            break;
        }
        if (!started && marker == 0x55u) {
            started = true;
            start_cycle = (uint64_t)avr->cycle;
        }
        if (started && marker == 0xa5u) {
            printf("AVR_MAILBOX_PASS cycles=%" PRIu64 "\n", (uint64_t)avr->cycle);
            printf("AVR_INTERVAL cycles=%" PRIu64 "\n", (uint64_t)avr->cycle - start_cycle);
            result = 0;
            break;
        }
        if (started && (marker == 0xe1u || marker == 0xe2u || marker == 0xe3u)) {
            fprintf(stderr, "AVR_MAILBOX_FAIL marker=0x%02x cycles=%" PRIu64 "\n",
                    (unsigned)marker, (uint64_t)avr->cycle);
            result = 3;
            break;
        }
    }
    if (result == 4) {
        fprintf(stderr, "AVR_CYCLE_TIMEOUT started=%d cycles=%" PRIu64 "\n",
                started ? 1 : 0, (uint64_t)avr->cycle);
    }
    avr_terminate(avr);
    return result;
}
