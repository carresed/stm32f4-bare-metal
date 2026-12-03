/* System clock for the Black Pill STM32F401: 84 MHz from the 25 MHz crystal, 48 MHz for USB. */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

enum clock_source { CLOCK_HSE_PLL = 1, CLOCK_HSI_PLL = 2 };

struct clock_status {
    uint32_t source;      /* enum clock_source: HSI_PLL means the crystal did not start */
    uint32_t sysclk_hz;   /* 84 MHz */
    uint32_t hclk_hz;     /* AHB: 84 MHz */
    uint32_t pclk1_hz;    /* APB1: 42 MHz (max for the F401) */
    uint32_t pclk2_hz;    /* APB2: 84 MHz */
    uint32_t pll48_hz;    /* USB OTG FS, SDIO, RNG: must be exactly 48 MHz */
    uint32_t hse_wait;    /* loops spent waiting for HSERDY */
};

extern struct clock_status clock_status;

/* Switch SYSCLK to the PLL at 84 MHz. Uses the HSE crystal, falls back to HSI if it does not start.
 * Returns the clock source. Updates SystemCoreClock. */
enum clock_source clock_init(void);

/* Output a clock on MCO1 (PA8) to check it with a scope or frequency counter: PLL / 4 = 21 MHz. */
void clock_mco1_pll_div4(void);

#endif
