/*
 * 04-iwdg: independent watchdog, about 1 s, and why the board reset.
 *
 * At boot the reset cause is read from RCC->CSR (watchdog, software, NRST pin, power-on,
 * brown-out...) and kept with a boot counter in RAM that the startup code does not clear.
 * Commands on the console:
 *     status        reset cause, boot count, watchdog settings
 *     feed <ms>     refresh the watchdog every <ms> (default 100). 1500 is too slow: reset
 *     hang          stop refreshing: the console counts until the watchdog fires
 *     reset         software reset, for comparison
 *
 * The watchdog runs from LSI (~32 kHz, but anywhere from 17 to 47 kHz on the F401), so the
 * real timeout is not exactly 1 s: `hang` measures it, and the next boot prints it.
 * After a reset the USB port disappears and comes back: reopen the terminal.
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-15-stm32-iwdg-watchdog-production/
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx.h"
#include "board.h"
#include "console.h"

#define IWDG_PRESCALER 3u    /* /32: 32 kHz LSI -> 1 kHz */
#define IWDG_RELOAD    999u  /* 1000 ticks: ~1 s */

/* Survives a reset (not a power cycle): see .noinit in the linker script. */
#define KEEP_MAGIC 0x1D6C0DE5u
static struct {
    uint32_t magic;
    uint32_t boots;
    uint32_t hang_ms;   /* ms since the last refresh, updated by `hang` until the watchdog fires */
} keep __attribute__((section(".noinit")));

static uint32_t reset_flags;
static uint32_t hang_before;  /* hang_ms of the previous run, captured at boot */
static uint32_t feed_ms = 100;
static uint32_t fed;          /* millis() of the last refresh */

static void iwdg_start(void)
{
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;  /* do not fire while halted in a debugger */
    IWDG->KR = 0xCCCC;   /* start (also starts LSI). From now on only a reset stops it */
    IWDG->KR = 0x5555;   /* unlock PR and RLR */
    IWDG->PR = IWDG_PRESCALER;
    IWDG->RLR = IWDG_RELOAD;
    while (IWDG->SR) {   /* PVU/RVU: values crossing into the LSI domain */
    }
    IWDG->KR = 0xAAAA;   /* refresh */
}

static void iwdg_feed(void)
{
    IWDG->KR = 0xAAAA;
    fed = millis();
}

static void print_reset_cause(void)
{
    static const struct { uint32_t bit; const char *name; } f[] = {
        { RCC_CSR_IWDGRSTF, "independent watchdog" },
        { RCC_CSR_WWDGRSTF, "window watchdog" },
        { RCC_CSR_SFTRSTF, "software (NVIC_SystemReset)" },
        { RCC_CSR_LPWRRSTF, "low-power" },
        { RCC_CSR_PORRSTF, "power-on" },
        { RCC_CSR_BORRSTF, "brown-out" },
        { RCC_CSR_PINRSTF, "NRST pin" },
    };
    /* Every internal reset also drives the NRST pin low, so PINRSTF comes with all the others:
     * on its own it means the button (or an external reset). */
    uint32_t flags = reset_flags;
    if (flags & ~RCC_CSR_PINRSTF & ~RCC_CSR_RMVF)
        flags &= ~RCC_CSR_PINRSTF;
    printf("reset cause:");
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++)
        if (flags & f[i].bit)
            printf(" %s", f[i].name);
    printf("\r\n");
    if ((flags & RCC_CSR_IWDGRSTF) && hang_before)
        printf("the watchdog fired %lu ms after the last refresh (nominal 1000: LSI is not 32 kHz)\r\n",
               (unsigned long)hang_before);
}

static void status(void)
{
    print_reset_cause();
    printf("boot #%lu since power-on, watchdog ~%u ms (LSI /32, reload %u), feeding every %lu ms\r\n",
           (unsigned long)keep.boots, IWDG_RELOAD + 1, IWDG_RELOAD, (unsigned long)feed_ms);
}

static void hang(void)
{
    printf("hanging: no more refresh. ms since the last one:\r\n");
    uint32_t next = 100;
    for (;;) {                      /* interrupts still run: USB keeps printing */
        uint32_t t = millis() - fed;
        keep.hang_ms = t;
        if (t >= next) {
            printf("%lu ms\r\n", (unsigned long)t);
            next += 100;
        }
    }
}

int main(void)
{
    reset_flags = RCC->CSR;
    RCC->CSR |= RCC_CSR_RMVF;       /* clear the flags for the next reset */
    if (keep.magic != KEEP_MAGIC || (reset_flags & (RCC_CSR_PORRSTF | RCC_CSR_BORRSTF))) {
        keep.magic = KEEP_MAGIC;    /* power-on: RAM holds garbage */
        keep.boots = 0;
        keep.hang_ms = 0;
    }
    keep.boots++;
    hang_before = keep.hang_ms;
    keep.hang_ms = 0;

    board_init();
    iwdg_start();
    console_init();

    char line[32];
    fed = millis();

    for (;;) {
        if (millis() - fed >= feed_ms)
            iwdg_feed();

        if (console_opened()) {
            printf("\r\nstm32f4-bare-metal / 04-iwdg\r\n");
            status();
            printf("commands: status, feed <ms>, hang, reset\r\n> ");
        }

        int n = console_readline(line, sizeof line);
        if (n < 0)
            continue;
        if (!strcmp(line, "status")) {
            status();
        } else if (!strncmp(line, "feed ", 5) && atoi(line + 5) > 0) {
            feed_ms = (uint32_t)atoi(line + 5);
            printf("feeding every %lu ms%s\r\n", (unsigned long)feed_ms,
                   feed_ms > IWDG_RELOAD ? ": too slow, expect a reset" : "");
        } else if (!strcmp(line, "hang")) {
            hang();
        } else if (!strcmp(line, "reset")) {
            printf("software reset\r\n");
            delay_ms(20);
            NVIC_SystemReset();
        } else if (n) {
            printf("commands: status, feed <ms>, hang, reset\r\n");
        }
        printf("> ");
    }
}
