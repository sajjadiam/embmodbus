/** @file avr_supervisor_control.c
 * @brief Positive and negative controls for the AVR result protocol.
 */
#include <stdlib.h>
#include <assert.h>

#ifndef CONTROL
#error "CONTROL must be selected by the test runner"
#endif

int embmodbus_test_main(void)
{
#if CONTROL == 0
    return 0;
#elif CONTROL == 1
    return 1;
#elif CONTROL == 2
    abort();
#elif CONTROL == 3
    exit(EXIT_FAILURE);
#elif CONTROL == 4
    for (;;) { }
#elif CONTROL == 5
    assert(0);
    return 0;
#else
#error "Unknown CONTROL"
#endif
}
