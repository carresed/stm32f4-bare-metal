/* RTC on LSE (falls back to LSI), calendar, alarm A, backup registers. From 06-rtc-backup. */
#ifndef RTC_H
#define RTC_H

#include <stdint.h>

struct rtc_time {
    int year, month, day, weekday;  /* weekday 1 = Monday .. 7 = Sunday */
    int hour, min, sec, ms;
};

/* Start the RTC, or attach to it if it is already running (after a reset it keeps going).
 * The first time it is set to the build time. Returns the clock source name. */
const char *rtc_init(void);

void rtc_get(struct rtc_time *t);
void rtc_set(int year, int month, int day, int hour, int min, int sec);

void rtc_alarm_in(uint32_t seconds);  /* 1..59 */
int rtc_alarm_fired(void);            /* 1 once per alarm */

uint32_t rtc_bkp_read(int n);         /* backup registers 0..19 (0 is used by this module) */
void rtc_bkp_write(int n, uint32_t v);

extern const char *const rtc_weekday_names[8];

#endif
