/* See 06-rtc-backup for the step-by-step version. */
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx.h"
#include "rtc.h"
#include "board.h"

#define RTC_MAGIC 0x32F4C10Cu  /* in BKP0R: the RTC has been set up */

const char *const rtc_weekday_names[8] = { "", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };

static uint32_t prediv_s = 255;
static volatile int alarm_flag;

static uint32_t bcd(uint32_t v) { return ((v / 10) << 4) | (v % 10); }
static int unbcd(uint32_t b) { return (int)((b >> 4) * 10 + (b & 0xF)); }
static void unlock(void) { RTC->WPR = 0xCA; RTC->WPR = 0x53; }
static void lock(void) { RTC->WPR = 0xFF; }

static void wait_sync(void)
{
    RTC->ISR &= ~RTC_ISR_RSF;
    while (!(RTC->ISR & RTC_ISR_RSF)) {
    }
}

static uint32_t weekday(int y, int m, int d)
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3)
        y--;
    int w = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    return w ? (uint32_t)w : 7u;
}

void rtc_set(int y, int mo, int d, int h, int mi, int s)
{
    unlock();
    RTC->ISR |= RTC_ISR_INIT;
    while (!(RTC->ISR & RTC_ISR_INITF)) {
    }
    RTC->TR = bcd((uint32_t)h) << 16 | bcd((uint32_t)mi) << 8 | bcd((uint32_t)s);
    RTC->DR = bcd((uint32_t)(y % 100)) << 16 | weekday(y, mo, d) << 13 | bcd((uint32_t)mo) << 8 | bcd((uint32_t)d);
    RTC->ISR &= ~RTC_ISR_INIT;
    lock();
    wait_sync();
}

static void set_build_time(void)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char m[4] = { __DATE__[0], __DATE__[1], __DATE__[2], 0 };
    int mo = (int)((strstr(months, m) - months) / 3) + 1;
    rtc_set(atoi(__DATE__ + 7), mo, atoi(__DATE__ + 4), atoi(__TIME__), atoi(__TIME__ + 3), atoi(__TIME__ + 6));
}

static const char *source_name(void)
{
    return (RCC->BDCR & RCC_BDCR_RTCSEL) == RCC_BDCR_RTCSEL_0 ? "LSE 32.768 kHz crystal" : "LSI (no crystal)";
}

const char *rtc_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR |= PWR_CR_DBP;

    if (!(RTC->BKP0R == RTC_MAGIC && (RCC->BDCR & RCC_BDCR_RTCEN))) {
        RCC->BDCR |= RCC_BDCR_BDRST;
        RCC->BDCR &= ~RCC_BDCR_BDRST;
        RCC->BDCR |= RCC_BDCR_LSEON;
        uint32_t t0 = millis();
        while (!(RCC->BDCR & RCC_BDCR_LSERDY) && millis() - t0 < 3000) {
        }
        if (RCC->BDCR & RCC_BDCR_LSERDY) {
            RCC->BDCR |= RCC_BDCR_RTCSEL_0;
            prediv_s = 255;
        } else {
            RCC->BDCR &= ~RCC_BDCR_LSEON;
            RCC->CSR |= RCC_CSR_LSION;
            while (!(RCC->CSR & RCC_CSR_LSIRDY)) {
            }
            RCC->BDCR |= RCC_BDCR_RTCSEL_1;
            prediv_s = 249;
        }
        RCC->BDCR |= RCC_BDCR_RTCEN;
        unlock();
        RTC->ISR |= RTC_ISR_INIT;
        while (!(RTC->ISR & RTC_ISR_INITF)) {
        }
        RTC->PRER = prediv_s;
        RTC->PRER = prediv_s | 127u << 16;
        RTC->ISR &= ~RTC_ISR_INIT;
        lock();
        set_build_time();
        RTC->BKP0R = RTC_MAGIC;
    } else {
        wait_sync();
        prediv_s = RTC->PRER & RTC_PRER_PREDIV_S;
    }

    EXTI->RTSR |= EXTI_RTSR_TR17;
    EXTI->IMR |= EXTI_IMR_MR17;
    NVIC_EnableIRQ(RTC_Alarm_IRQn);
    return source_name();
}

void rtc_get(struct rtc_time *t)
{
    uint32_t ssr = RTC->SSR, tr = RTC->TR, dr = RTC->DR;
    t->year = 2000 + unbcd(dr >> 16 & 0xFF);
    t->month = unbcd(dr >> 8 & 0x1F);
    t->day = unbcd(dr & 0x3F);
    t->weekday = (int)(dr >> 13 & 7);
    t->hour = unbcd(tr >> 16 & 0x3F);
    t->min = unbcd(tr >> 8 & 0x7F);
    t->sec = unbcd(tr & 0x7F);
    t->ms = (int)((prediv_s - ssr) * 1000u / (prediv_s + 1));
}

void RTC_Alarm_IRQHandler(void)
{
    RTC->ISR &= ~RTC_ISR_ALRAF;
    EXTI->PR = EXTI_PR_PR17;
    alarm_flag = 1;
}

void rtc_alarm_in(uint32_t n)
{
    uint32_t s = ((uint32_t)unbcd(RTC->TR & 0x7F) + n) % 60;
    (void)RTC->DR;
    unlock();
    RTC->CR &= ~RTC_CR_ALRAE;
    while (!(RTC->ISR & RTC_ISR_ALRAWF)) {
    }
    RTC->ALRMAR = RTC_ALRMAR_MSK4 | RTC_ALRMAR_MSK3 | RTC_ALRMAR_MSK2 | bcd(s);
    RTC->ISR &= ~RTC_ISR_ALRAF;
    RTC->CR |= RTC_CR_ALRAE | RTC_CR_ALRAIE;
    lock();
}

int rtc_alarm_fired(void)
{
    int f = alarm_flag;
    alarm_flag = 0;
    return f;
}

uint32_t rtc_bkp_read(int n)
{
    return (&RTC->BKP0R)[n];
}

void rtc_bkp_write(int n, uint32_t v)
{
    (&RTC->BKP0R)[n] = v;
}
