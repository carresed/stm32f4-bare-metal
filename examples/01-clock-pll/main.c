/*
 * 01-clock-pll: 16 MHz HSI at reset -> 84 MHz from the 25 MHz crystal.
 *
 * What you see on the Black Pill alone:
 *   LED PC13 blinks at exactly 1 Hz (500 ms on, 500 ms off, from SysTick at 84 MHz).
 *   If the crystal does not start, the clock falls back to HSI and the LED blinks fast (5 Hz).
 *   PA8 outputs PLL / 4 = 21 MHz (MCO1) for a scope or frequency counter, if you have one.
 *
 * With the debugger: `print clock_status` and `print cycles_per_ms` (should be 84000).
 */
#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"

volatile uint32_t cycles_per_ms;

int main(void)
{
    board_init();
    clock_mco1_pll_div4();

    /* Cross-check SysTick against the CPU cycle counter: 1 ms must be 84000 cycles. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    uint32_t t = millis();
    while (millis() == t) {
    }
    uint32_t c0 = DWT->CYCCNT;
    t = millis();
    while (millis() == t) {
    }
    cycles_per_ms = DWT->CYCCNT - c0;

    uint32_t half = clock_status.source == CLOCK_HSE_PLL ? 500u : 100u;
    for (;;) {
        led_toggle();
        delay_ms(half);
    }
}
