/* Text console over USB CDC: printf, single keys and command lines, all non-blocking. */
#ifndef CONSOLE_H
#define CONSOLE_H

void console_init(void);            /* starts USB CDC (needs board_init() first) */

int console_open(void);             /* 1 while a terminal has the port open */
int console_opened(void);           /* 1 once, right after a terminal opens the port */

int console_getc(void);             /* next received byte, or -1 */

/* Line editing: echo, backspace, Ctrl+C, up/down arrows for the last 8 lines. Call it in the
 * main loop: returns the length when Enter is pressed (buf is NUL-terminated), -1 while the
 * line is not complete. */
int console_readline(char *buf, int size);

/* Print the prompt (NULL: the last one) followed by the line being edited. */
void console_prompt(const char *prompt);

/* Messages that arrive while the user is typing (a button, an alarm):
 *     console_async_begin(); printf("[alarm]\r\n"); console_async_end();
 * clears the half-typed line, prints the message, then restores prompt and line. */
void console_async_begin(void);
void console_async_end(void);

#endif
