/** @file avr_test_entry.c
 * @brief Test-only AVR startup adapter and explicit result mailbox.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <stddef.h>

_Static_assert(CHAR_BIT == 8 && sizeof(int) == 2 && sizeof(size_t) == 2 &&
               sizeof(void *) == 2, "AVR 16-bit ABI required");

/* Only the test supervisor reads this byte; never linked into production. */
volatile uint8_t embmodbus_test_result;
int embmodbus_test_main(void);

static int discard_output(char ch, FILE *stream)
{
    (void)ch;
    (void)stream;
    return 0;
}

static FILE output = FDEV_SETUP_STREAM(discard_output, NULL, _FDEV_SETUP_WRITE);

static _Noreturn void finish(uint8_t result)
{
    embmodbus_test_result = result;
    for (;;) { }
}

_Noreturn void __wrap_abort(void)
{
    finish(0xe2u);
}

_Noreturn void __wrap_exit(int status)
{
    (void)status;
    /* Only a normal test-main return can signal success. */
    finish(0xe3u);
}

int main(void)
{
    stdout = &output;
    stderr = &output;
    embmodbus_test_result = 0x55u;
    const int result = embmodbus_test_main();
    finish(result == 0 ? 0xa5u : 0xe1u);
}
