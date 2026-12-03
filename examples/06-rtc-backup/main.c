/*
 * 06-rtc-backup: the real-time clock on the 32.768 kHz crystal (LSE), alarm, 1 Hz wakeup and the
 * backup registers.
 *
 * The RTC lives in the backup domain: a reset or a re-flash does not stop it, and the 20 backup
 * registers keep their value. On the first start the clock is set to the build time.
 * Power cycles lose it unless a coin cell is on the VB pin (on the Black Pill VBAT is tied to 3V3).
 *
 *     ./flash.sh rtc-backup
 *     screen /dev/cu.usbmodem101 115200
 * Commands: time, set YYYY-MM-DD HH:MM:SS, alarm <s>, watch, bkp, reinit
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-20-stm32-rtc-backup-domain-tamper-wakeup/
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx.h"
#include "board.h"
#include "console.h"

#define RTC_MAGIC 0x32F4C10Cu  /* in BKP0R: the RTC has been set up */

static const char *source = "?";
static uint32_t lse_ms;          /* LSE start-up time on this boot, 0 if it was already running */
static uint32_t prediv_s;
static volatile int alarm_fired, tick;

/* ---------- BCD helpers ---------- */

static uint32_t bcd(uint32_t v) { return ((v / 10) << 4) | (v % 10); }
static uint32_t unbcd(uint32_t b) { return (b >> 4) * 10 + (b & 0xF); }

/* 1 = Monday ... 7 = Sunday (RTC_DR WDU). Sakamoto's method. */
static uint32_t weekday(int y, int m, int d)
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3)
        y--;
    int w = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;  /* 0 = Sunday */
    return w ? (uint32_t)w : 7u;
}

/* ---------- RTC access ---------- */

static void rtc_unlock(void) { RTC->WPR = 0xCA; RTC->WPR = 0x53; }
static void rtc_lock(void) { RTC->WPR = 0xFF; }

static void rtc_set(int y, int mo, int d, int h, int mi, int s)
{
    rtc_unlock();
    RTC->ISR |= RTC_ISR_INIT;
    while (!(RTC->ISR & RTC_ISR_INITF)) {
    }
    RTC->TR = bcd((uint32_t)h) << 16 | bcd((uint32_t)mi) << 8 | bcd((uint32_t)s);
    RTC->DR = bcd((uint32_t)(y % 100)) << 16 | weekday(y, mo, d) << 13 | bcd((uint32_t)mo) << 8 | bcd((uint32_t)d);
    RTC->ISR &= ~RTC_ISR_INIT;
    rtc_lock();
    RTC->ISR &= ~RTC_ISR_RSF;  /* wait until the shadow registers show the new time */
    while (!(RTC->ISR & RTC_ISR_RSF)) {
    }
}

/* Build time: __DATE__ is "Dec  3 2026", __TIME__ is "14:53:06". */
static void rtc_set_build_time(void)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char m[4] = { __DATE__[0], __DATE__[1], __DATE__[2], 0 };
    int mo = (int)((strstr(months, m) - months) / 3) + 1;
    rtc_set(atoi(__DATE__ + 7), mo, atoi(__DATE__ + 4), atoi(__TIME__), atoi(__TIME__ + 3), atoi(__TIME__ + 6));
}

static void rtc_init(int force)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR |= PWR_CR_DBP;  /* the backup domain is write protected after reset */

    if (!force && RTC->BKP0R == RTC_MAGIC && (RCC->BDCR & RCC_BDCR_RTCEN)) {
        /* Already running: only wait for the shadow registers to resync after the reset. */
        RTC->ISR &= ~RTC_ISR_RSF;
        while (!(RTC->ISR & RTC_ISR_RSF)) {
        }
        uint32_t sel = (RCC->BDCR & RCC_BDCR_RTCSEL) >> RCC_BDCR_RTCSEL_Pos;
        source = sel == 1 ? "LSE 32.768 kHz crystal" : "LSI (no crystal)";
        prediv_s = RTC->PRER & RTC_PRER_PREDIV_S;
        return;
    }

    /* The RTC clock source can only be chosen once: reset the backup domain to start clean. */
    RCC->BDCR |= RCC_BDCR_BDRST;
    RCC->BDCR &= ~RCC_BDCR_BDRST;

    RCC->BDCR |= RCC_BDCR_LSEON;
    uint32_t t0 = millis();
    while (!(RCC->BDCR & RCC_BDCR_LSERDY) && millis() - t0 < 3000) {
    }
    uint32_t async = 127;
    if (RCC->BDCR & RCC_BDCR_LSERDY) {
        lse_ms = millis() - t0;
        RCC->BDCR |= RCC_BDCR_RTCSEL_0;          /* 01 = LSE */
        prediv_s = 255;                          /* 32768 / 128 / 256 = 1 Hz */
        source = "LSE 32.768 kHz crystal";
    } else {
        RCC->BDCR &= ~RCC_BDCR_LSEON;
        RCC->CSR |= RCC_CSR_LSION;
        while (!(RCC->CSR & RCC_CSR_LSIRDY)) {
        }
        RCC->BDCR |= RCC_BDCR_RTCSEL_1;          /* 10 = LSI, ~32 kHz, not accurate */
        prediv_s = 249;
        source = "LSI (no crystal)";
    }
    RCC->BDCR |= RCC_BDCR_RTCEN;

    rtc_unlock();
    RTC->ISR |= RTC_ISR_INIT;
    while (!(RTC->ISR & RTC_ISR_INITF)) {
    }
    RTC->PRER = prediv_s;                        /* two separate writes, synchronous first */
    RTC->PRER = prediv_s | async << 16;
    RTC->ISR &= ~RTC_ISR_INIT;
    rtc_lock();

    rtc_set_build_time();
    RTC->BKP0R = RTC_MAGIC;
    RTC->BKP1R = 0;  /* boot counter */
}

static void print_time(void)
{
    uint32_t ssr = RTC->SSR;  /* sub-seconds first: reading TR freezes the shadow until DR is read */
    uint32_t tr = RTC->TR, dr = RTC->DR;
    static const char *const days[] = { "", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };
    printf("20%02lu-%02lu-%02lu %s %02lu:%02lu:%02lu.%03lu\r\n",
           (unsigned long)unbcd(dr >> 16 & 0xFF), (unsigned long)unbcd(dr >> 8 & 0x1F),
           (unsigned long)unbcd(dr & 0x3F), days[dr >> 13 & 7],
           (unsigned long)unbcd(tr >> 16 & 0x3F), (unsigned long)unbcd(tr >> 8 & 0x7F),
           (unsigned long)unbcd(tr & 0x7F),
           (unsigned long)((prediv_s - ssr) * 1000u / (prediv_s + 1)));
}

/* ---------- alarm A and wakeup timer, through EXTI 17 and 22 ---------- */

void RTC_Alarm_IRQHandler(void)
{
    RTC->ISR &= ~RTC_ISR_ALRAF;
    EXTI->PR = EXTI_PR_PR17;
    alarm_fired = 1;
}

void RTC_WKUP_IRQHandler(void)
{
    RTC->ISR &= ~RTC_ISR_WUTF;
    EXTI->PR = EXTI_PR_PR22;
    tick = 1;
}

static void irq_init(void)
{
    EXTI->RTSR |= EXTI_RTSR_TR17 | EXTI_RTSR_TR22;
    EXTI->IMR |= EXTI_IMR_MR17 | EXTI_IMR_MR22;
    NVIC_EnableIRQ(RTC_Alarm_IRQn);
    NVIC_EnableIRQ(RTC_WKUP_IRQn);
}

/* Alarm in n seconds (1-59): match on the seconds field only, the rest masked. */
static void alarm_in(uint32_t n)
{
    uint32_t s = (unbcd(RTC->TR & 0x7F) + n) % 60;
    (void)RTC->DR;  /* unlock the shadow registers */
    rtc_unlock();
    RTC->CR &= ~RTC_CR_ALRAE;
    while (!(RTC->ISR & RTC_ISR_ALRAWF)) {
    }
    RTC->ALRMAR = RTC_ALRMAR_MSK4 | RTC_ALRMAR_MSK3 | RTC_ALRMAR_MSK2 | bcd(s);
    RTC->ISR &= ~RTC_ISR_ALRAF;
    RTC->CR |= RTC_CR_ALRAE | RTC_CR_ALRAIE;
    rtc_lock();
}

static void wakeup_1hz(int on)
{
    rtc_unlock();
    RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
    if (on) {
        while (!(RTC->ISR & RTC_ISR_WUTWF)) {
        }
        RTC->WUTR = 0;                                               /* every 1 tick of... */
        RTC->CR = (RTC->CR & ~RTC_CR_WUCKSEL) | RTC_CR_WUCKSEL_2;    /* ...ck_spre, 1 Hz */
        RTC->ISR &= ~RTC_ISR_WUTF;
        RTC->CR |= RTC_CR_WUTE | RTC_CR_WUTIE;
    }
    rtc_lock();
}

/* ---------- console ---------- */

static void info(void)
{
    printf("clock: %s", source);
    if (lse_ms)
        printf(", started in %lu ms", (unsigned long)lse_ms);
    printf("\r\nboots since the RTC was set (BKP1R): %lu\r\n", (unsigned long)RTC->BKP1R);
}

#define HELP "commands: time, set YYYY-MM-DD HH:MM:SS, alarm <s>, watch, bkp, reinit\r\n"

int main(void)
{
    board_init();
    rtc_init(0);
    RTC->BKP1R = RTC->BKP1R + 1;
    irq_init();
    console_init();

    char line[40];
    int watching = 0;

    for (;;) {
        if (alarm_fired) {
            alarm_fired = 0;
            led_toggle();
            printf("\r\n*** alarm *** ");
            print_time();
            printf("> ");
        }
        if (tick) {
            tick = 0;
            print_time();
        }
        if (console_opened()) {
            printf("\r\nstm32f4-bare-metal / 06-rtc-backup\r\n");
            info();
            print_time();
            printf(HELP "> ");
        }

        if (watching) {
            if (console_getc() >= 0) {  /* any key stops it */
                watching = 0;
                wakeup_1hz(0);
                printf("> ");
            }
            continue;
        }

        int n = console_readline(line, sizeof line);
        if (n < 0)
            continue;
        int y, mo, d, h, mi, s;
        if (!strcmp(line, "time")) {
            print_time();
        } else if (sscanf(line, "set %d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) == 6 && y >= 2000 && y < 2100) {
            rtc_set(y, mo, d, h, mi, s);
            print_time();
        } else if (!strncmp(line, "alarm ", 6) && atoi(line + 6) > 0 && atoi(line + 6) < 60) {
            alarm_in((uint32_t)atoi(line + 6));
            printf("alarm A in %d s\r\n", atoi(line + 6));
        } else if (!strcmp(line, "watch")) {
            printf("1 Hz wakeup interrupt, any key to stop\r\n");
            watching = 1;
            wakeup_1hz(1);
            continue;
        } else if (!strcmp(line, "bkp")) {
            volatile uint32_t *b = &RTC->BKP0R;
            for (int i = 0; i < 5; i++)
                printf("BKP%dR = 0x%08lX\r\n", i, (unsigned long)b[i]);
        } else if (!strcmp(line, "reinit")) {
            rtc_init(1);
            info();
            print_time();
        } else if (n) {
            printf(HELP);
        }
        printf("> ");
    }
}
