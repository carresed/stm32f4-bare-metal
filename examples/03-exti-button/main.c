/*
 * 03-exti-button: the KEY button (PA0 to GND) on an EXTI interrupt, with debounce.
 *
 * The interrupt fires on both edges and only counts them and stamps the time. The main loop
 * accepts a new state once the pin has been quiet for 20 ms. The console shows how many edges
 * the EXTI saw for every press and release: anything above 1 is contact bounce, i.e. what
 * an interrupt without debounce would have counted as extra presses.
 *
 *     ./flash.sh exti-button
 *     screen /dev/cu.usbmodem101 115200
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-11-stm32-exti-external-interrupt-register-level/
 */
#include <stdio.h>
#include "stm32f4xx.h"
#include "board.h"
#include "console.h"

#define DEBOUNCE_MS 20u

static volatile uint32_t edges;      /* every edge on PA0, bounces included */
static volatile uint32_t last_edge;  /* millis() of the last one */

void EXTI0_IRQHandler(void)
{
    EXTI->PR = EXTI_PR_PR0;  /* write 1 to clear, first thing */
    edges++;
    last_edge = millis();
}

static void exti_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    SYSCFG->EXTICR[0] &= ~SYSCFG_EXTICR1_EXTI0;  /* line 0 <- port A (0000) */
    EXTI->RTSR |= EXTI_RTSR_TR0;                 /* release */
    EXTI->FTSR |= EXTI_FTSR_TR0;                 /* press: the button pulls PA0 low */
    EXTI->PR = EXTI_PR_PR0;
    EXTI->IMR |= EXTI_IMR_MR0;
    NVIC_SetPriority(EXTI0_IRQn, 8);
    NVIC_EnableIRQ(EXTI0_IRQn);
}

int main(void)
{
    board_init();   /* PA0 input with pull-up */
    console_init();
    exti_init();

    int state = 0;  /* debounced: 1 = pressed */
    uint32_t presses = 0, total_bounces = 0, edges_seen = 0, pressed_at = 0;

    for (;;) {
        if (console_opened())
            printf("\r\nstm32f4-bare-metal / 03-exti-button\r\n"
                   "press KEY. EXTI on both edges, %u ms debounce in the main loop.\r\n"
                   "presses so far: %lu, bounce edges filtered: %lu\r\n\r\n",
                   DEBOUNCE_MS, (unsigned long)presses, (unsigned long)total_bounces);

        if (millis() - last_edge < DEBOUNCE_MS)
            continue;               /* still bouncing (or just moved) */
        int level = button_pressed();
        if (level == state)
            continue;

        state = level;
        uint32_t e = edges;
        uint32_t n = e - edges_seen;  /* edges for this change; 1 if the contact was clean */
        edges_seen = e;
        uint32_t extra = n > 1 ? n - 1 : 0;
        total_bounces += extra;

        if (state) {
            presses++;
            pressed_at = millis();
            led_set(1);
            printf("press #%lu   edges %lu", (unsigned long)presses, (unsigned long)n);
        } else {
            led_set(0);
            printf("   release after %lu ms   edges %lu",
                   (unsigned long)(millis() - pressed_at), (unsigned long)n);
        }
        if (extra)
            printf(" (%lu bounce%s)", (unsigned long)extra, extra > 1 ? "s" : "");
        if (!state)
            printf("\r\n");
    }
}
