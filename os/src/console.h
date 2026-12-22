/* Text console on the 240x128 LCD: 40 columns x 16 rows of 6x8 cells. */
#pragma once
#include <stdint.h>

#define CON_COLS 40
#define CON_ROWS 16

/* The text on screen, kept in RAM so tests and debuggers can read it. */
extern char console_text[CON_ROWS][CON_COLS];

void con_init(void);
void con_clear(void);
void con_putc(char c);            /* '\n' newline, '\b' erase left */
void con_puts(const char *s);
void con_hex(uint32_t v, int digits);
void con_dec(uint32_t v);
void con_cursor(int on);
void con_redraw(void);            /* repaint the LCD from console_text */
