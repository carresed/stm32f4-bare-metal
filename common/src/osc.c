/* See 08-timer-capture for the step-by-step version. */
#include "stm32f4xx.h"
#include "osc.h"
#include "board.h"
#include "clock.h"

static volatile uint32_t first, last, edges, skip;

void TIM5_IRQHandler(void)
{
    uint32_t sr = TIM5->SR;
    if (sr & TIM_SR_CC4IF) {
        uint32_t c = TIM5->CCR4;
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
        TIM5->SR = ~TIM_SR_CC4OF;
}

uint64_t osc_measure(enum osc which, uint32_t ms)
{
    if (which == OSC_LSI) {
        RCC->CSR |= RCC_CSR_LSION;
        while (!(RCC->CSR & RCC_CSR_LSIRDY)) {
        }
    } else if (!(RCC->BDCR & RCC_BDCR_LSERDY)) {
        return 0;
    }
    RCC->APB1ENR |= RCC_APB1ENR_TIM5EN;
    (void)RCC->APB1ENR;
    TIM5->CR1 = 0;
    TIM5->PSC = 0;
    TIM5->ARR = 0xFFFFFFFFu;
    TIM5->OR = (uint32_t)which << TIM_OR_TI4_RMP_Pos;
    TIM5->CCMR2 = TIM_CCMR2_CC4S_0 | (3u << TIM_CCMR2_IC4PSC_Pos);  /* every 8th edge */
    TIM5->CCER = TIM_CCER_CC4E;
    TIM5->EGR = TIM_EGR_UG;
    TIM5->SR = 0;
    skip = 2;
    edges = 0;
    TIM5->DIER = TIM_DIER_CC4IE;
    NVIC_SetPriority(TIM5_IRQn, 4);
    NVIC_EnableIRQ(TIM5_IRQn);
    TIM5->CR1 = TIM_CR1_CEN;

    delay_ms(ms);

    NVIC_DisableIRQ(TIM5_IRQn);
    TIM5->CR1 = 0;
    uint32_t e = edges, span = last - first;
    if (!e || !span)
        return 0;
    return (uint64_t)e * 8u * (2ull * clock_status.pclk1_hz) * 1000u / span;
}
