/*
 * 02-usb-cdc: the Black Pill's own USB-C port as a serial port, no USB-serial adapter.
 *
 * Plug the USB-C cable, then on the Mac:
 *     ls /dev/tty.usbmodem*
 *     screen /dev/tty.usbmodemXXXX 115200        (quit: Ctrl+A, K, Y)
 * Any baud rate works: it is USB, the value is ignored.
 *
 * Everything you type comes back (Enter becomes CR LF). Ctrl+T prints the USB counters.
 * printf() goes to the port as well.
 *
 * LED: fast blink = not enumerated yet, slow blink = enumerated, steady = terminal open.
 *
 * Opening the port at 1200 baud reboots into the USB bootloader (the Arduino "1200 bps touch"),
 * so ./flash.sh can re-flash over USB without pressing BOOT0.
 */
#include <stdio.h>
#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"
#include "usb_cdc.h"

/* printf -> USB. Waits while the host is reading, gives up after 100 ms without progress
 * (terminal closed or stuck), so printf never hangs the firmware. */
int _write(int fd, const char *buf, int len)
{
    (void)fd;
    int done = 0;
    uint32_t t = millis();
    while (done < len && usb_cdc_dtr() && millis() - t < 100) {
        int n = usb_cdc_write(buf + done, len - done);
        if (n)
            t = millis();
        done += n;
    }
    return len;
}

static void banner(void)
{
    printf("\r\n"
           "stm32f4-bare-metal / 02-usb-cdc\r\n"
           "STM32F401 at %lu MHz (%s), USB full speed, registers only\r\n"
           "type something: it comes back. Ctrl+T = USB counters\r\n\r\n",
           (unsigned long)(clock_status.sysclk_hz / 1000000u),
           clock_status.source == CLOCK_HSE_PLL ? "25 MHz crystal" : "HSI, no crystal");
}

static void stats(void)
{
    printf("\r\n[resets %lu  setups %lu  stalls %lu  rx %lu  tx %lu  overflow %lu  baud %lu]\r\n",
           (unsigned long)usb_cdc_stats.resets, (unsigned long)usb_cdc_stats.setups,
           (unsigned long)usb_cdc_stats.stalls, (unsigned long)usb_cdc_stats.rx_bytes,
           (unsigned long)usb_cdc_stats.tx_bytes, (unsigned long)usb_cdc_stats.rx_overflow,
           (unsigned long)usb_cdc_baud());
}

int main(void)
{
    board_init();
    usb_cdc_init();

    int was_open = 0;
    uint32_t blink = millis();

    for (;;) {
        if (usb_cdc_baud() == 1200) {
            delay_ms(50);  /* let the status stage of SET_LINE_CODING finish */
            reboot_to_bootloader();
        }

        int open = usb_cdc_dtr();
        if (open && !was_open) {
            delay_ms(50);  /* let the terminal settle before the first bytes */
            banner();
        }
        was_open = open;

        uint8_t buf[64];
        int n = usb_cdc_read(buf, sizeof buf);
        for (int i = 0; i < n; i++) {
            if (buf[i] == 0x14)            /* Ctrl+T */
                stats();
            else if (buf[i] == '\r')
                usb_cdc_write("\r\n", 2);
            else
                usb_cdc_write(&buf[i], 1);
        }

        if (open) {
            led_set(1);
        } else {
            uint32_t period = usb_cdc_configured() ? 1000 : 200;
            if (millis() - blink >= period / 2) {
                blink = millis();
                led_toggle();
            }
        }
    }
}
