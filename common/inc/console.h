/* Text console over USB CDC: printf, single keys and command lines, all non-blocking. */
#ifndef CONSOLE_H
#define CONSOLE_H

void console_init(void);            /* starts USB CDC (needs board_init() first) */

int console_open(void);             /* 1 while a terminal has the port open */
int console_opened(void);           /* 1 once, right after a terminal opens the port */

int console_getc(void);             /* next received byte, or -1 */

/* Line editing with echo and backspace. Call it in the main loop: returns the length when Enter
 * is pressed (buf is NUL-terminated), -1 while the line is not complete. */
int console_readline(char *buf, int size);

#endif
