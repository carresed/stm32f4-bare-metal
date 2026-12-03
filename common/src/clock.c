/*
 * 84 MHz system clock, registers only.
 *
 *   HSE 25 MHz / PLLM 25 = 1 MHz VCO input (the reference manual recommends 2 MHz for less jitter,
 *                          but 1 MHz is the only divider that also gives exactly 48 MHz for USB)
 *   x PLLN 336           = 336 MHz VCO (192..432 MHz)
 *   / PLLP 4             = 84 MHz SYSCLK (F401 max)
 *   / PLLQ 7             = 48 MHz for USB OTG FS
 *
 * Order matters: voltage scale before the PLL, flash wait states before the switch,
 * APB1 prescaler before the switch (APB1 max is 42 MHz).
 * Blog: https://blog.carrese.eu/articles/2026-05-31-stm32-rcc-pll-flash-latency/
 */
#include "stm32f4xx.h"
#include "clock.h"

#define HSE_TIMEOUT 200000u  /* ~50 ms at 16 MHz; a 25 MHz crystal starts in 1-2 ms */

struct clock_status clock_status;

enum clock_source clock_init(void)
{
    /* Voltage scale 2 (up to 84 MHz). Changing VOS needs the PWR clock. */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR = (PWR->CR & ~PWR_CR_VOS) | (2u << PWR_CR_VOS_Pos);

    /* Start the crystal, with a timeout: a board without HSE must still boot. */
    RCC->CR |= RCC_CR_HSEON;
    uint32_t n = 0;
    while (!(RCC->CR & RCC_CR_HSERDY) && n < HSE_TIMEOUT)
        n++;
    int hse = (RCC->CR & RCC_CR_HSERDY) != 0;
    if (!hse)
        RCC->CR &= ~RCC_CR_HSEON;
    clock_status.hse_wait = n;

    /* PLL: 1 MHz input from either source, then the same multipliers. The PLL must be off. */
    RCC->CR &= ~RCC_CR_PLLON;
    while (RCC->CR & RCC_CR_PLLRDY) {
    }
    RCC->PLLCFGR = ((hse ? 25u : 16u) << RCC_PLLCFGR_PLLM_Pos)
                 | (336u << RCC_PLLCFGR_PLLN_Pos)
                 | (1u << RCC_PLLCFGR_PLLP_Pos)        /* 01 = /4 */
                 | (7u << RCC_PLLCFGR_PLLQ_Pos)
                 | (hse ? RCC_PLLCFGR_PLLSRC_HSE : RCC_PLLCFGR_PLLSRC_HSI);
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {
    }

    /* 2 wait states at 84 MHz and 2.7-3.6 V, plus prefetch and caches. Read back before going on. */
    FLASH->ACR = FLASH_ACR_LATENCY_2WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
    while ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_2WS) {
    }

    /* AHB /1, APB1 /2, APB2 /1, then switch and wait for the switch to happen. */
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2))
              | RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_PPRE2_DIV1;
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
    }

    SystemCoreClockUpdate();
    clock_status.source = hse ? CLOCK_HSE_PLL : CLOCK_HSI_PLL;
    clock_status.sysclk_hz = SystemCoreClock;
    clock_status.hclk_hz = SystemCoreClock;
    clock_status.pclk1_hz = SystemCoreClock / 2;
    clock_status.pclk2_hz = SystemCoreClock;
    clock_status.pll48_hz = (hse ? HSE_VALUE : 16000000u) / (hse ? 25u : 16u) * 336u / 7u;
    return (enum clock_source)clock_status.source;
}

void clock_mco1_pll_div4(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    (void)RCC->AHB1ENR;
    GPIOA->OSPEEDR |= 3u << (8 * 2);                                     /* very high speed */
    GPIOA->AFR[1] &= ~(0xFu << ((8 - 8) * 4));                           /* AF0 = MCO1 */
    GPIOA->MODER = (GPIOA->MODER & ~(3u << (8 * 2))) | (2u << (8 * 2));  /* alternate function */
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_MCO1 | RCC_CFGR_MCO1PRE))
              | (3u << RCC_CFGR_MCO1_Pos)       /* 11 = PLL */
              | (6u << RCC_CFGR_MCO1PRE_Pos);   /* 110 = /4 */
}
