#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"

static volatile uint32_t ticks;

void board_init(void)
{
    clock_init();
    SysTick_Config(SystemCoreClock / 1000u);

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOCEN;
    (void)RCC->AHB1ENR;

    GPIOC->BSRR = GPIO_BSRR_BS13;                                         /* LED off */
    GPIOC->MODER = (GPIOC->MODER & ~(3u << (13 * 2))) | (1u << (13 * 2)); /* output */

    GPIOA->MODER &= ~(3u << (0 * 2));                                     /* PA0 input */
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3u << (0 * 2))) | (1u << (0 * 2));   /* pull-up */
}

void led_set(int on)
{
    GPIOC->BSRR = on ? GPIO_BSRR_BR13 : GPIO_BSRR_BS13;
}

void led_toggle(void)
{
    GPIOC->ODR ^= GPIO_ODR_OD13;
}

int button_pressed(void)
{
    return !(GPIOA->IDR & GPIO_IDR_ID0);
}

uint32_t millis(void)
{
    return ticks;
}

void delay_ms(uint32_t ms)
{
    uint32_t start = ticks;
    while (ticks - start < ms)
        __WFI();
}
