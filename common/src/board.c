#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"

static volatile uint32_t ticks;

#define BOOTLOADER_MAGIC 0xB007DF00u
#define SYSTEM_MEMORY    0x1FFF0000u  /* ST bootloader in ROM */

static uint32_t boot_request __attribute__((section(".noinit")));

void reboot_to_bootloader(void)
{
    boot_request = BOOTLOADER_MAGIC;
    NVIC_SystemReset();
}

/* Right after reset, before any clock or peripheral is touched: the bootloader expects the chip
 * as it is out of reset (HSI, no interrupts), so jumping later from a running app is fragile. */
static void jump_to_bootloader_if_requested(void)
{
    if (boot_request != BOOTLOADER_MAGIC)
        return;
    boot_request = 0;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    SYSCFG->MEMRMP = 1;  /* system memory mapped at 0x00000000, like a BOOT0 boot */
    uint32_t sp = *(volatile uint32_t *)SYSTEM_MEMORY;
    uint32_t pc = *(volatile uint32_t *)(SYSTEM_MEMORY + 4);
    __set_MSP(sp);
    ((void (*)(void))pc)();
}

void SysTick_Handler(void)
{
    ticks++;
}

void board_init(void)
{
    jump_to_bootloader_if_requested();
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
