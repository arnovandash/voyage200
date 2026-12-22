#include "console.h"
#include "font.h"
#include "hw.h"
#include "lib.h"

char console_text[CON_ROWS][CON_COLS];
static int cur_row, cur_col;      /* cur_col == CON_COLS: wrap pending */
static int cursor_on, cursor_x, cursor_y;

/* Write 6 pixels (bits 5-0, left to right) at x, y; xor = toggle instead. */
static void put6(int x, int y, uint8_t bits, int xor)
{
    volatile uint8_t *p = LCD_MEM + y * LCD_STRIDE + (x >> 3);
    int shift = 16 - 6 - (x & 7);
    uint16_t v = (uint16_t)(bits << shift), m = (uint16_t)(0x3F << shift);
    uint16_t old = (uint16_t)(p[0] << 8 | p[1]);
    uint16_t nw = xor ? (old ^ v) : ((old & ~m) | v);
    p[0] = (uint8_t)(nw >> 8);
    p[1] = (uint8_t)nw;
}

static void draw_cell(int row, int col)
{
    char c = console_text[row][col];
    const uint8_t *g = font5x7[(c >= 0x20 && c < 0x7F ? c : '?') - 0x20];
    int x = col * 6, y = row * 8;
    for (int r = 0; r < 8; r++) put6(x, y + r, (uint8_t)(g[r] << 1), 0);
}

void con_cursor(int on)
{
    if (on == cursor_on) return;
    cursor_on = on;
    if (on) {
        cursor_x = (cur_col < CON_COLS ? cur_col : CON_COLS - 1) * 6;
        cursor_y = cur_row * 8 + 7;
    }
    put6(cursor_x, cursor_y, 0x3E, 1);   /* underline, xor */
}

void con_clear(void)
{
    con_cursor(0);
    memset(console_text, ' ', sizeof console_text);
    memset((void *)LCD_MEM, 0, LCD_STRIDE * LCD_H);
    cur_row = cur_col = 0;
}

void con_init(void) { cursor_on = 0; con_clear(); }

static void scroll(void)
{
    memmove(console_text[0], console_text[1], sizeof console_text - CON_COLS);
    memset(console_text[CON_ROWS - 1], ' ', CON_COLS);
    memmove((void *)LCD_MEM, (const void *)(LCD_MEM + 8 * LCD_STRIDE), (CON_ROWS - 1) * 8 * LCD_STRIDE);
    memset((void *)(LCD_MEM + (CON_ROWS - 1) * 8 * LCD_STRIDE), 0, 8 * LCD_STRIDE);
}

static void newline(void)
{
    cur_col = 0;
    if (++cur_row == CON_ROWS) { scroll(); cur_row = CON_ROWS - 1; }
}

void con_putc(char c)
{
    int was = cursor_on;
    con_cursor(0);
    if (c == '\n') {
        newline();
    } else if (c == '\b') {
        if (cur_col > 0) {
            cur_col--;   /* from a pending wrap this erases the last column */
            console_text[cur_row][cur_col] = ' ';
            draw_cell(cur_row, cur_col);
        }
    } else {
        if (cur_col == CON_COLS) newline();      /* wrap only when more text follows */
        console_text[cur_row][cur_col] = c;
        draw_cell(cur_row, cur_col);
        cur_col++;
    }
    con_cursor(was);
}

void con_puts(const char *s) { while (*s) con_putc(*s++); }

void con_hex(uint32_t v, int digits)
{
    for (int i = digits - 1; i >= 0; i--) con_putc("0123456789ABCDEF"[(v >> (i * 4)) & 15]);
}

void con_dec(uint32_t v)
{
    char buf[11];
    int n = 0;
    do { buf[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) con_putc(buf[--n]);
}

void con_redraw(void)
{
    int was = cursor_on;
    cursor_on = 0;
    for (int r = 0; r < CON_ROWS; r++)
        for (int c = 0; c < CON_COLS; c++) draw_cell(r, c);
    con_cursor(was);
}
