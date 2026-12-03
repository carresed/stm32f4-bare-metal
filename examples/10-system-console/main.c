/*
 * 10-system-console: one shell over USB for everything the other examples do.
 *
 *     ./flash.sh system-console
 *     screen /dev/cu.usbmodem101 115200
 *
 * Type `help`. Up/down arrows recall the last commands, Ctrl+C drops the line. KEY presses and
 * RTC alarms are printed when they happen, without breaking the line being typed.
 *
 * Built from the common modules: clock, board, usb_cdc, console, rtc, sensors, osc, flash_log,
 * fault. Each one has a standalone example (01-09) that explains it step by step.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"
#include "console.h"
#include "usb_cdc.h"
#include "rtc.h"
#include "sensors.h"
#include "osc.h"
#include "flash_log.h"
#include "fault.h"

#define VERSION "1.0"

/* ---------- state ---------- */

static uint32_t reset_flags;
static const char *rtc_source;
static uint32_t boots, nv_value, boot_log_err;
static uint32_t key_presses;
static int wdt_on;
static uint32_t wdt_fed;
static enum { LED_OFF, LED_ON, LED_BLINK } led_mode = LED_BLINK;
static int monitoring;

/* ---------- helpers ---------- */

static void wdt_feed(void)
{
    if (wdt_on) {
        IWDG->KR = 0xAAAA;
        wdt_fed = millis();
    }
}

static void print_uptime(uint32_t ms)
{
    uint32_t s = ms / 1000;
    printf("%lud %02lu:%02lu:%02lu", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24),
           (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}

static void print_time(void)
{
    struct rtc_time t;
    rtc_get(&t);
    printf("%04d-%02d-%02d %s %02d:%02d:%02d", t.year, t.month, t.day, rtc_weekday_names[t.weekday],
           t.hour, t.min, t.sec);
}

static void print_c100(int32_t v)
{
    printf("%s%ld.%02ld", v < 0 ? "-" : "", (long)(labs(v) / 100), (long)(labs(v) % 100));
}

static void print_reset_cause(void)
{
    static const struct { uint32_t bit; const char *name; } f[] = {
        { RCC_CSR_IWDGRSTF, "watchdog" }, { RCC_CSR_WWDGRSTF, "window watchdog" },
        { RCC_CSR_SFTRSTF, "software" }, { RCC_CSR_LPWRRSTF, "low-power" },
        { RCC_CSR_PORRSTF, "power-on" }, { RCC_CSR_BORRSTF, "brown-out" },
        { RCC_CSR_PINRSTF, "NRST pin" },
    };
    uint32_t flags = reset_flags;
    if (flags & ~RCC_CSR_PINRSTF & ~RCC_CSR_RMVF)
        flags &= ~RCC_CSR_PINRSTF;  /* every internal reset also pulls NRST */
    const char *sep = "";
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) {
        if (flags & f[i].bit) {
            printf("%s%s", sep, f[i].name);
            sep = ", ";
        }
    }
    if (!*sep)
        printf("none (started by the bootloader after a USB flash)");
}

/* Messages that arrive on their own: keep the typed line intact, and no prompt during monitor. */
static void event_begin(void)
{
    if (!monitoring)
        console_async_begin();
}

static void event_end(void)
{
    if (!monitoring)
        console_async_end();
}

/* ---------- commands ---------- */

typedef void (*cmd_fn)(int argc, char **argv);
struct cmd { const char *name, *args, *help; cmd_fn fn; };
static const struct cmd commands[];

static void cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (const struct cmd *c = commands; c->name; c++)
        printf("  %-8s %-22s %s\r\n", c->name, c->args, c->help);
}

static void cmd_info(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const uint32_t *uid = (const uint32_t *)UID_BASE;
    printf("firmware   stm32f4-bare-metal system-console " VERSION ", built " __DATE__ " " __TIME__ "\r\n");
    printf("chip       STM32F401, device 0x%03lX rev 0x%04lX, %u KB flash, UID %08lX%08lX%08lX\r\n",
           (unsigned long)(DBGMCU->IDCODE & 0xFFF), (unsigned long)(DBGMCU->IDCODE >> 16),
           *(const uint16_t *)FLASHSIZE_BASE, (unsigned long)uid[2], (unsigned long)uid[1],
           (unsigned long)uid[0]);
    printf("clock      %lu MHz from the %s, APB1 %lu MHz, USB 48 MHz\r\n",
           (unsigned long)(clock_status.sysclk_hz / 1000000u),
           clock_status.source == CLOCK_HSE_PLL ? "25 MHz crystal" : "HSI (no crystal!)",
           (unsigned long)(clock_status.pclk1_hz / 1000000u));
    printf("rtc        %s\r\n", rtc_source);
    printf("uptime     ");
    print_uptime(millis());
    printf("\r\nreset      ");
    print_reset_cause();
    printf("\r\nboots      %lu (flash log, %lu of %lu records used)\r\n", (unsigned long)boots,
           (unsigned long)flash_log_used(), (unsigned long)flash_log_slots());
    printf("watchdog   %s\r\n", wdt_on ? "running (~1 s)" : "off");
}

static void cmd_uptime(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    print_uptime(millis());
    printf("\r\n");
}

static void cmd_sensors(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    uint32_t mv;
    int32_t c100;
    sensors_read(&mv, &c100);
    printf("VDDA %lu.%03lu V   chip ", (unsigned long)(mv / 1000), (unsigned long)(mv % 1000));
    print_c100(c100);
    printf(" C\r\n");
}

static void cmd_time(int argc, char **argv)
{
    int y, mo, d, h, mi, s;
    if (argc == 4 && !strcmp(argv[1], "set") && sscanf(argv[2], "%d-%d-%d", &y, &mo, &d) == 3
        && sscanf(argv[3], "%d:%d:%d", &h, &mi, &s) == 3 && y >= 2000 && y < 2100) {
        rtc_set(y, mo, d, h, mi, s);
    } else if (argc != 1) {
        printf("usage: time [set YYYY-MM-DD HH:MM:SS]\r\n");
        return;
    }
    print_time();
    printf("\r\n");
}

static void cmd_alarm(int argc, char **argv)
{
    int s = argc == 2 ? atoi(argv[1]) : 0;
    if (s < 1 || s > 59) {
        printf("usage: alarm <1-59 seconds>\r\n");
        return;
    }
    rtc_alarm_in((uint32_t)s);
    printf("RTC alarm A in %d s\r\n", s);
}

static void cmd_osc(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("measuring with TIM5 input capture, 0.5 s each...\r\n");
    wdt_feed();
    uint64_t lsi = osc_measure(OSC_LSI, 500);
    wdt_feed();
    uint64_t lse = osc_measure(OSC_LSE, 500);
    wdt_feed();
    printf("LSI %lu.%03lu Hz (watchdog clock: \"1 s\" lasts %lu ms)\r\n", (unsigned long)(lsi / 1000),
           (unsigned long)(lsi % 1000), lsi ? (unsigned long)(32000000000ull / lsi) : 0ul);
    if (lse) {
        int64_t ppm100 = ((int64_t)lse - 32768000) * 100000000 / 32768000;
        printf("LSE %lu.%03lu Hz (%c%ld.%02ld ppm against the 25 MHz crystal)\r\n",
               (unsigned long)(lse / 1000), (unsigned long)(lse % 1000), ppm100 < 0 ? '-' : '+',
               (long)(llabs(ppm100) / 100), (long)(llabs(ppm100) % 100));
    } else {
        printf("LSE not running\r\n");
    }
}

static void cmd_led(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "on"))
        led_mode = LED_ON;
    else if (argc == 2 && !strcmp(argv[1], "off"))
        led_mode = LED_OFF;
    else if (argc == 2 && !strcmp(argv[1], "blink"))
        led_mode = LED_BLINK;
    else
        printf("usage: led on|off|blink\r\n");
}

static void cmd_key(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("KEY is %s, pressed %lu times since boot\r\n", button_pressed() ? "down" : "up",
           (unsigned long)key_presses);
}

static void cmd_nv(int argc, char **argv)
{
    if (argc == 2) {
        nv_value = (uint32_t)strtoul(argv[1], 0, 0);
        uint32_t err = flash_log_append(boots, nv_value);
        if (err)
            printf("flash error 0x%02lX\r\n", (unsigned long)err);
    } else if (argc != 1) {
        printf("usage: nv [value]\r\n");
        return;
    }
    printf("nv = %lu (kept in flash: survives power-off and re-flashing)\r\n", (unsigned long)nv_value);
}

static void cmd_wdt(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "on") && !wdt_on) {
        DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;
        IWDG->KR = 0xCCCC;
        IWDG->KR = 0x5555;
        IWDG->PR = 3;      /* LSI / 32 */
        IWDG->RLR = 999;   /* 1000 ticks, ~1 s */
        while (IWDG->SR) {
        }
        wdt_on = 1;
        wdt_feed();
    } else if (argc != 1 && !(argc == 2 && !strcmp(argv[1], "on"))) {
        printf("usage: wdt [on]\r\n");
        return;
    }
    printf("watchdog %s\r\n", wdt_on ? "on: only a reset stops it. `hang` to see it fire" : "off. `wdt on` starts it");
}

static void cmd_hang(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("main loop stuck%s\r\n", wdt_on ? ": the watchdog will reset the board" : " forever: `wdt on` first, or press NRST");
    for (;;) {
    }
}

static void cmd_crash(int argc, char **argv)
{
    if (argc == 1) {
        if (fault_pending())
            fault_print();
        else
            printf("no crash recorded. crash <%s>\r\n", fault_trigger_names);
    } else if (!strcmp(argv[1], "clear")) {
        fault_clear();
    } else {
        printf("crashing (%s)... reopen the terminal after the reset\r\n", argv[1]);
        delay_ms(20);
        if (!fault_trigger(argv[1]))
            printf("unknown. crash <%s>\r\n", fault_trigger_names);
    }
}

static void cmd_usb(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("bus resets %lu, control requests %lu, stalls %lu, rx %lu B, tx %lu B, rx overflow %lu\r\n",
           (unsigned long)usb_cdc_stats.resets, (unsigned long)usb_cdc_stats.setups,
           (unsigned long)usb_cdc_stats.stalls, (unsigned long)usb_cdc_stats.rx_bytes,
           (unsigned long)usb_cdc_stats.tx_bytes, (unsigned long)usb_cdc_stats.rx_overflow);
}

static void cmd_monitor(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("time, sensors and uptime once a second. Any key stops\r\n");
    monitoring = 1;
}

static void cmd_reboot(int argc, char **argv)
{
    (void)argc;
    printf("%s\r\n", argv[0][0] == 'd' ? "rebooting into the USB bootloader" : "rebooting");
    delay_ms(20);
    if (argv[0][0] == 'd')
        reboot_to_bootloader();
    NVIC_SystemReset();
}

static const struct cmd commands[] = {
    { "help", "", "this list", cmd_help },
    { "info", "", "chip, clock, uptime, reset cause, boots", cmd_info },
    { "uptime", "", "time since reset", cmd_uptime },
    { "sensors", "", "supply voltage and chip temperature (ADC)", cmd_sensors },
    { "time", "[set DATE TIME]", "RTC date and time", cmd_time },
    { "alarm", "<seconds>", "RTC alarm A", cmd_alarm },
    { "osc", "", "measure LSI and LSE with a timer", cmd_osc },
    { "led", "on|off|blink", "the blue LED", cmd_led },
    { "key", "", "KEY button state and count", cmd_key },
    { "nv", "[value]", "a number kept in flash", cmd_nv },
    { "wdt", "[on]", "independent watchdog", cmd_wdt },
    { "hang", "", "stop the main loop", cmd_hang },
    { "crash", "[type|clear]", "last fault, or cause one", cmd_crash },
    { "usb", "", "USB counters", cmd_usb },
    { "monitor", "", "live readings", cmd_monitor },
    { "reboot", "", "software reset", cmd_reboot },
    { "dfu", "", "reboot into the USB bootloader", cmd_reboot },
    { 0, 0, 0, 0 },
};

static void run(char *line)
{
    char *argv[6];
    int argc = 0;
    for (char *t = strtok(line, " "); t && argc < 6; t = strtok(0, " "))
        argv[argc++] = t;
    if (!argc)
        return;
    for (const struct cmd *c = commands; c->name; c++) {
        if (!strcmp(argv[0], c->name)) {
            c->fn(argc, argv);
            return;
        }
    }
    printf("%s: unknown command, try help\r\n", argv[0]);
}

/* ---------- main loop ---------- */

static void banner(void)
{
    printf("\r\nstm32f4-bare-metal system console " VERSION " - STM32F401 Black Pill, registers only\r\n");
    printf("boot #%lu, reset: ", (unsigned long)boots);
    print_reset_cause();
    printf("\r\n");
    if (boot_log_err)
        printf("flash log error 0x%02lX\r\n", (unsigned long)boot_log_err);
    if (fault_pending()) {
        printf("\r\n");
        fault_print();
        printf("(`crash clear` to forget it)\r\n");
    }
    printf("type help\r\n\r\n");
}

int main(void)
{
    reset_flags = RCC->CSR;
    RCC->CSR |= RCC_CSR_RMVF;

    board_init();
    fault_init();
    rtc_source = rtc_init();
    sensors_init();

    struct flash_record r;
    if (flash_log_latest(&r)) {
        boots = r.boots;
        nv_value = r.value;
    }
    boots++;
    boot_log_err = flash_log_append(boots, nv_value);

    console_init();

    char line[64];
    int key_state = 0;
    uint32_t key_change = 0, blink = 0, mon = 0;

    for (;;) {
        if (wdt_on && millis() - wdt_fed >= 100)
            wdt_feed();

        if (console_opened()) {
            monitoring = 0;
            banner();
            console_prompt("> ");
        }

        /* KEY, debounced: accept a new level after 20 ms of stability */
        int k = button_pressed();
        if (k != key_state && millis() - key_change >= 20) {
            key_state = k;
            key_change = millis();
            if (k) {
                key_presses++;
                if (console_open()) {
                    event_begin();
                    printf("[KEY pressed, %lu]\r\n", (unsigned long)key_presses);
                    event_end();
                }
            }
        } else if (k == key_state) {
            key_change = millis();
        }

        if (rtc_alarm_fired() && console_open()) {
            event_begin();
            printf("[RTC alarm] ");
            print_time();
            printf("\r\n");
            event_end();
        }

        if (led_mode == LED_BLINK) {
            if (millis() - blink >= 500) {
                blink = millis();
                led_toggle();
            }
        } else {
            led_set(led_mode == LED_ON || key_state);
        }

        if (monitoring) {
            if (console_getc() >= 0) {
                monitoring = 0;
                console_prompt(0);
            } else if (millis() - mon >= 1000) {
                mon = millis();
                uint32_t mv;
                int32_t c100;
                sensors_read(&mv, &c100);
                print_time();
                printf("   VDDA %lu.%03lu V   chip ", (unsigned long)(mv / 1000), (unsigned long)(mv % 1000));
                print_c100(c100);
                printf(" C   up ");
                print_uptime(millis());
                printf("\r\n");
            }
            continue;
        }

        if (console_readline(line, sizeof line) >= 0) {
            run(line);
            if (!monitoring)
                console_prompt(0);
        }
    }
}
