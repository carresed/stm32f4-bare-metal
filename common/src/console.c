#include <stdio.h>
#include "console.h"
#include "usb_cdc.h"
#include "board.h"

static int was_open;
static int line_len;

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

int console_readline(char *buf, int size)
{
    int c;
    while ((c = console_getc()) >= 0) {
        if (c == '\r' || c == '\n') {
            if (c == '\n' && line_len == 0)
                continue;               /* LF after CR */
            usb_cdc_write("\r\n", 2);
            buf[line_len] = 0;
            int n = line_len;
            line_len = 0;
            return n;
        }
        if (c == 0x7F || c == '\b') {   /* backspace */
            if (line_len) {
                line_len--;
                usb_cdc_write("\b \b", 3);
            }
        } else if (c >= ' ' && line_len < size - 1) {
            buf[line_len++] = (char)c;
            usb_cdc_write(&buf[line_len - 1], 1);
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
