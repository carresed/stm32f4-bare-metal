#include <stdio.h>
#include <string.h>
#include "console.h"
#include "usb_cdc.h"
#include "board.h"

#define LINE_MAX 64
#define HISTORY  8

static int was_open;

static char line[LINE_MAX];
static int line_len;
static const char *prompt = "> ";

static char history[HISTORY][LINE_MAX];
static int hist_count;   /* lines stored */
static int hist_pos;     /* 0 = editing a new line, n = n-th previous line */

static int esc_state;    /* 0 = none, 1 = got ESC, 2 = got ESC [ or ESC O */

void console_init(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);  /* newlib buffers stdout until '\n': a prompt would wait */
    usb_cdc_init();
}

int console_open(void)
{
    return usb_cdc_dtr();
}

int console_opened(void)
{
    int open = usb_cdc_dtr();
    int rising = open && !was_open;
    was_open = open;
    if (rising)
        delay_ms(50);  /* the terminal may still be setting the port up */
    return rising;
}

int console_getc(void)
{
    unsigned char c;
    return usb_cdc_read(&c, 1) ? c : -1;
}

static void puts_raw(const char *s)
{
    printf("%s", s);
}

void console_prompt(const char *p)
{
    if (p)
        prompt = p;
    puts_raw(prompt);
    if (line_len)
        printf("%.*s", line_len, line);
}

void console_async_begin(void)
{
    puts_raw("\r\033[K");  /* back to column 0, clear the half-typed line */
}

void console_async_end(void)
{
    console_prompt(0);     /* prompt and the half-typed line again */
}

/* Replace the line being edited with history entry hist_pos (0 = empty). */
static void recall(void)
{
    const char *s = hist_pos ? history[(hist_count - hist_pos) % HISTORY] : "";
    line_len = (int)strlen(s);
    memcpy(line, s, (size_t)line_len);
    console_async_begin();
    console_prompt(0);
}

static void remember(const char *s, int n)
{
    if (!n)
        return;
    if (hist_count && !strcmp(history[(hist_count - 1) % HISTORY], s))
        return;  /* same as the last one */
    memcpy(history[hist_count % HISTORY], s, (size_t)n + 1);
    hist_count++;
}

int console_readline(char *buf, int size)
{
    int c;
    if (size > LINE_MAX)
        size = LINE_MAX;
    while ((c = console_getc()) >= 0) {
        if (esc_state == 1) {
            esc_state = (c == '[' || c == 'O') ? 2 : 0;
            continue;
        }
        if (esc_state == 2) {
            esc_state = 0;
            int max = hist_count < HISTORY ? hist_count : HISTORY;
            if (c == 'A' && hist_pos < max) {         /* up */
                hist_pos++;
                recall();
            } else if (c == 'B' && hist_pos > 0) {    /* down */
                hist_pos--;
                recall();
            }
            continue;                                 /* other keys (left, right...) ignored */
        }
        if (c == 0x1B) {
            esc_state = 1;
        } else if (c == '\r' || c == '\n') {
            if (c == '\n' && line_len == 0)
                continue;               /* LF after CR */
            usb_cdc_write("\r\n", 2);
            int n = line_len < size - 1 ? line_len : size - 1;
            memcpy(buf, line, (size_t)n);
            buf[n] = 0;
            remember(buf, n);
            line_len = 0;
            hist_pos = 0;
            return n;
        } else if (c == 0x7F || c == '\b') {   /* backspace */
            if (line_len) {
                line_len--;
                usb_cdc_write("\b \b", 3);
            }
        } else if (c == 0x03) {                /* Ctrl+C: drop the line */
            line_len = 0;
            hist_pos = 0;
            puts_raw("^C\r\n");
            console_prompt(0);
        } else if (c >= ' ' && c < 0x7F && line_len < size - 1) {
            line[line_len++] = (char)c;
            usb_cdc_write(&line[line_len - 1], 1);
        }
    }
    return -1;
}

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
