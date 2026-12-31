/* Text console on the 240x128 LCD:
 *   CON_MODE_60x21 (default): 60 columns x 21 rows of 4x6 cells
 *   CON_MODE_40x16:           40 columns x 16 rows of 6x8 cells
 * Supports a minimal VT100/ANSI escape subset. */
#pragma once
#include <stdint.h>

#define CON_MAX_COLS   60
#define CON_MAX_ROWS   21
#define CON_MODE_40x16 0
#define CON_MODE_60x21 1

/* The text and attributes on screen, kept in RAM so tests and debuggers can read them. */
extern char console_text[CON_MAX_ROWS][CON_MAX_COLS];
extern uint8_t console_attr[CON_MAX_ROWS][CON_MAX_COLS]; /* bit 0 = inverse */
extern uint8_t con_cols, con_rows, con_mode;

void con_init(void);
void con_set_mode(int mode);
void con_clear(void);
void con_putc(char c);            /* ASCII, control chars, and VT100/ANSI CSI subset */
void con_puts(const char *s);
void con_hex(uint32_t v, int digits);
void con_dec(uint32_t v);
void con_cursor(int on);
void con_redraw(void);            /* repaint the LCD from console_text */
