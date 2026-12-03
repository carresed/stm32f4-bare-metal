/* WeAct Black Pill STM32F401: LED on PC13 (active low), KEY button on PA0 (to GND), 1 ms tick. */
#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>

void board_init(void);          /* clock_init(), SysTick at 1 kHz, LED and button */

void led_set(int on);
void led_toggle(void);
int button_pressed(void);       /* raw level, no debounce */

uint32_t millis(void);
void delay_ms(uint32_t ms);

/* Reset into the ST system bootloader (USB DFU on PA11/PA12), as if BOOT0 were held.
 * Then flash with: STM32_Programmer_CLI -c port=USB1 ... (./flash.sh does it). */
void reboot_to_bootloader(void);

#endif
