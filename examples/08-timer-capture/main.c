/*
 * 08-timer-capture: TIM5 input capture measures the two low-speed oscillators, no wires.
 *
 * On the F401, TIM5 channel 4 can take its input from LSI or LSE instead of a pin (TIM5_OR).
 * TIM5 is 32 bits and counts at 84 MHz, derived from the 25 MHz crystal. The capture prescaler
 * takes every 8th rising edge; over one second the interrupt collects ~4000 captures, and
 *     f = edges * 8 * 84 MHz / (last capture - first capture)
 *
 * What it tells you:
 *   LSI: the clock of the independent watchdog (04-iwdg). Nominal 32 kHz, 17-47 kHz on the F401:
 *        the real watchdog timeout follows from it.
 *   LSE: the 32.768 kHz watch crystal of the RTC (06-rtc-backup), in ppm against the 25 MHz
 *        crystal. Two crystals compared: the result is the sum of both errors.
 *
 *     ./flash.sh timer-capture
 *     screen /dev/cu.usbmodem101 115200
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-01-stm32-timer-input-capture-frequency-duty-cycle/
 */
#include <stdio.h>
#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"
#include "console.h"

#define CAPTURE_DIV 8u

static volatile uint32_t first, last, edges, skip;

void TIM5_IRQHandler(void)
{
    uint32_t sr = TIM5->SR;
    if (sr & TIM_SR_CC4IF) {
        uint32_t c = TIM5->CCR4;  /* reading CCR4 clears CC4IF */
        if (skip) {
            skip--;
            first = c;
            edges = 0;
        } else {
            last = c;
            edges++;
        }
    }
    if (sr & TIM_SR_CC4OF)
        TIM5->SR = ~TIM_SR_CC4OF;  /* a capture was missed: only possible if the IRQ is blocked */
}

enum src { LSI = 1, LSE = 2 };

static void select_input(enum src s)
{
    NVIC_DisableIRQ(TIM5_IRQn);
    TIM5->OR = (uint32_t)s << TIM_OR_TI4_RMP_Pos;  /* 01 = LSI, 10 = LSE */
    skip = 2;  /* the first capture after switching measures nothing useful */
    NVIC_EnableIRQ(TIM5_IRQn);
}

static int lse_start(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR |= PWR_CR_DBP;
    if (!(RCC->BDCR & RCC_BDCR_LSERDY)) {
        RCC->BDCR |= RCC_BDCR_LSEON;
        uint32_t t0 = millis();
        while (!(RCC->BDCR & RCC_BDCR_LSERDY) && millis() - t0 < 3000) {
        }
    }
    return (RCC->BDCR & RCC_BDCR_LSERDY) != 0;
}

static void timer_init(void)
{
    RCC->CSR |= RCC_CSR_LSION;
    while (!(RCC->CSR & RCC_CSR_LSIRDY)) {
    }
    RCC->APB1ENR |= RCC_APB1ENR_TIM5EN;
    (void)RCC->APB1ENR;
    TIM5->PSC = 0;            /* APB1 is 42 MHz with prescaler 2, so timers get 2 x 42 = 84 MHz */
    TIM5->ARR = 0xFFFFFFFFu;  /* free running, 32 bits: wraps every 51 s */
    TIM5->CCMR2 = TIM_CCMR2_CC4S_0                     /* IC4 on TI4 */
                | (3u << TIM_CCMR2_IC4PSC_Pos);        /* every 8th edge */
    TIM5->CCER = TIM_CCER_CC4E;                        /* rising edge, capture on */
    TIM5->DIER = TIM_DIER_CC4IE;
    TIM5->EGR = TIM_EGR_UG;
    TIM5->CR1 = TIM_CR1_CEN;
    NVIC_SetPriority(TIM5_IRQn, 4);
}

/* Frequency in mHz from the captures of the last window. */
static uint64_t read_mhz(uint32_t *n)
{
    NVIC_DisableIRQ(TIM5_IRQn);
    uint32_t e = edges, span = last - first;
    NVIC_EnableIRQ(TIM5_IRQn);
    *n = e;
    if (!e || !span)
        return 0;
    uint64_t timclk = 2ull * clock_status.pclk1_hz;
    return (uint64_t)e * CAPTURE_DIV * timclk * 1000u / span;
}

static void print_mhz(uint64_t mhz)
{
    printf("%lu.%03lu Hz", (unsigned long)(mhz / 1000), (unsigned long)(mhz % 1000));
}

int main(void)
{
    board_init();
    console_init();
    int have_lse = lse_start();
    timer_init();

    enum src cur = LSI;
    select_input(cur);
    uint32_t t = millis();

    for (;;) {
        if (console_opened())
            printf("\r\nstm32f4-bare-metal / 08-timer-capture\r\n"
                   "TIM5 CH4 input capture at %lu MHz, every %u edges, 1 s windows%s\r\n\r\n",
                   (unsigned long)(2 * clock_status.pclk1_hz / 1000000u), CAPTURE_DIV,
                   have_lse ? "" : ". LSE did not start: LSI only");

        if (millis() - t < 1000)
            continue;
        t = millis();

        uint32_t n;
        uint64_t f = read_mhz(&n);
        if (cur == LSI) {
            printf("LSI ");
            print_mhz(f);
            if (f)
                printf("   -> 04-iwdg's \"1 s\" watchdog really fires after %lu ms",
                       (unsigned long)(32000ull * 1000u * 1000u / f));
        } else {
            printf("LSE ");
            print_mhz(f);
            int64_t ppm100 = ((int64_t)f - 32768000) * 100000000 / 32768000;  /* 1/100 ppm */
            int64_t a = ppm100 < 0 ? -ppm100 : ppm100;
            printf("   %c%ld.%02ld ppm against the 25 MHz crystal", ppm100 < 0 ? '-' : '+',
                   (long)(a / 100), (long)(a % 100));
        }
        printf("   (%lu captures)\r\n", (unsigned long)n);
        led_toggle();

        if (have_lse)
            cur = cur == LSI ? LSE : LSI;
        select_input(cur);
        t = millis();
    }
}
