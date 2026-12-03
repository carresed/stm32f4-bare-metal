/* Measure LSI or LSE with TIM5 input capture against the 84 MHz clock. From 08-timer-capture. */
#ifndef OSC_H
#define OSC_H

#include <stdint.h>

enum osc { OSC_LSI = 1, OSC_LSE = 2 };

/* Blocks for `ms` milliseconds (interrupts keep running). Returns the frequency in mHz,
 * 0 if the oscillator is not running. */
uint64_t osc_measure(enum osc which, uint32_t ms);

#endif
