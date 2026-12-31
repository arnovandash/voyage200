#include "console.h"
#include "font.h"
#include "hw.h"
#include "lib.h"

char console_text[CON_MAX_ROWS][CON_MAX_COLS];
uint8_t console_attr[CON_MAX_ROWS][CON_MAX_COLS];
uint8_t con_cols, con_rows, con_mode;

static int cur_row, cur_col;      /* cur_col == con_cols: wrap pending */
static uint8_t cur_attr;
static int cursor_on, cursor_x, cursor_y;

/* Minimal VT100/ANSI parser state. */
enum { VT_NORMAL = 0, VT_ESC, VT_CSI };
static uint8_t vt_state;
static uint8_t vt_priv;
static int vt_params[2];
static int vt_nparam;
static uint8_t vt_has_digit;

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

/* Write 4 pixels (bits 3-0, left to right) at nibble-aligned x, y; xor = toggle. */
static void put4(int x, int y, uint8_t bits, int xor)
{
    volatile uint8_t *p = LCD_MEM + y * LCD_STRIDE + (x >> 3);
    uint8_t v, m;
    if (x & 4) { v = (uint8_t)(bits & 0x0F); m = 0x0F; }
    else       { v = (uint8_t)((bits & 0x0F) << 4); m = 0xF0; }
    *p = xor ? (uint8_t)(*p ^ v) : (uint8_t)((*p & ~m) | v);
}

static inline int cell_w(void) { return con_mode == CON_MODE_60x21 ? 4 : 6; }
static inline int cell_h(void) { return con_mode == CON_MODE_60x21 ? 6 : 8; }

static void draw_cell(int row, int col)
{
    char c = console_text[row][col];
    uint8_t inv = console_attr[row][col] & 1;
    int idx = (c >= 0x20 && c < 0x7F ? c : '?') - 0x20;
    if (con_mode == CON_MODE_60x21) {
        const uint8_t *g = font4x6[idx];
        int x = col * 4, y = row * 6;
        for (int r = 0; r < 6; r++) {
            uint8_t bits = (uint8_t)(g[r] & 0x0F);
            if (inv) bits ^= 0x0F;
            put4(x, y + r, bits, 0);
        }
    } else {
        const uint8_t *g = font5x7[idx];
        int x = col * 6, y = row * 8;
        for (int r = 0; r < 8; r++) {
            uint8_t bits = (uint8_t)((g[r] << 1) & 0x3F);
            if (inv) bits ^= 0x3F;
            put6(x, y + r, bits, 0);
        }
    }
}

void con_cursor(int on)
{
    if (on == cursor_on) return;
    cursor_on = on;
    if (on) {
        int col = cur_col < con_cols ? cur_col : con_cols - 1;
        cursor_x = col * cell_w();
        cursor_y = cur_row * cell_h() + cell_h() - 1;
    }
    if (con_mode == CON_MODE_60x21)
        put4(cursor_x, cursor_y, 0x0E, 1);
    else
        put6(cursor_x, cursor_y, 0x3E, 1);
}

void con_clear(void)
{
    con_cursor(0);
    memset(console_text, ' ', sizeof console_text);
    memset(console_attr, 0, sizeof console_attr);
    memset((void *)LCD_MEM, 0, LCD_STRIDE * LCD_H);
    cur_row = cur_col = 0;
    cur_attr = 0;
    vt_state = VT_NORMAL;
}

void con_set_mode(int mode)
{
    if (mode == CON_MODE_40x16) {
        con_mode = CON_MODE_40x16;
        con_cols = 40;
        con_rows = 16;
    } else {
        con_mode = CON_MODE_60x21;
        con_cols = 60;
        con_rows = 21;
    }
    con_clear();
}

void con_init(void)
{
    cursor_on = 0;
    con_set_mode(CON_MODE_60x21);
}

static void scroll(void)
{
    int ch = cell_h();
    int used_bytes = (con_rows - 1) * ch * LCD_STRIDE;
    memmove(console_text[0], console_text[1], (size_t)(con_rows - 1) * CON_MAX_COLS);
    memset(console_text[con_rows - 1], ' ', CON_MAX_COLS);
    memmove(console_attr[0], console_attr[1], (size_t)(con_rows - 1) * CON_MAX_COLS);
    memset(console_attr[con_rows - 1], 0, CON_MAX_COLS);
    memmove((void *)LCD_MEM, (const void *)(LCD_MEM + ch * LCD_STRIDE), (size_t)used_bytes);
    memset((void *)(LCD_MEM + used_bytes), 0, (size_t)ch * LCD_STRIDE);
}

static void newline(void)
{
    cur_col = 0;
    if (++cur_row >= con_rows) { scroll(); cur_row = con_rows - 1; }
}

static void clear_eol(void)
{
    for (int c = cur_col; c < con_cols; c++) {
        console_text[cur_row][c] = ' ';
        console_attr[cur_row][c] = 0;
        draw_cell(cur_row, c);
    }
}

static void vt_dispatch(char c, int *cursor_vis)
{
    int p0 = (vt_nparam >= 1 && vt_params[0] > 0) ? vt_params[0] : 0;
    int p1 = (vt_nparam >= 2 && vt_params[1] > 0) ? vt_params[1] : 0;
    switch (c) {
        case 'H':
        case 'f': {
            int r = p0 ? p0 - 1 : 0;
            int col = p1 ? p1 - 1 : 0;
            if (r >= con_rows) r = con_rows - 1;
            if (col >= con_cols) col = con_cols - 1;
            cur_row = r;
            cur_col = col;
            break;
        }
        case 'J':
            if (p0 == 2) con_clear();
            break;
        case 'K':
            if (p0 == 0) clear_eol();
            break;
        case 'A': {
            int n = p0 ? p0 : 1;
            cur_row = (cur_row > n) ? cur_row - n : 0;
            break;
        }
        case 'B': {
            int n = p0 ? p0 : 1;
            cur_row += n;
            if (cur_row >= con_rows) cur_row = con_rows - 1;
            break;
        }
        case 'C': {
            int n = p0 ? p0 : 1;
            cur_col += n;
            if (cur_col >= con_cols) cur_col = con_cols - 1;
            break;
        }
        case 'D': {
            int n = p0 ? p0 : 1;
            cur_col = (cur_col > n) ? cur_col - n : 0;
            break;
        }
        case 'm':
            if (vt_nparam == 0 || vt_params[0] == 0) cur_attr = 0;
            else if (vt_params[0] == 7) cur_attr = 1;
            break;
        case 'h':
            if (vt_priv && p0 == 25) *cursor_vis = 1;
            break;
        case 'l':
            if (vt_priv && p0 == 25) *cursor_vis = 0;
            break;
        default:
            break;
    }
}

void con_putc(char c)
{
    int was = cursor_on;
    con_cursor(0);

    if (vt_state == VT_ESC) {
        if (c == '[') {
            vt_state = VT_CSI;
            vt_priv = 0;
            vt_params[0] = vt_params[1] = 0;
            vt_nparam = 0;
            vt_has_digit = 0;
        } else {
            vt_state = VT_NORMAL;
        }
        con_cursor(was);
        return;
    }
    if (vt_state == VT_CSI) {
        if (c == '?' && vt_nparam == 0 && !vt_has_digit) {
            vt_priv = 1;
        } else if (c >= '0' && c <= '9') {
            if (vt_nparam == 0) vt_nparam = 1;
            if (vt_nparam <= 2) {
                vt_params[vt_nparam - 1] = vt_params[vt_nparam - 1] * 10 + (c - '0');
            }
            vt_has_digit = 1;
        } else if (c == ';') {
            if (vt_nparam == 0) vt_nparam = 1;
            if (vt_nparam < 2) vt_nparam++;
            vt_has_digit = 0;
        } else if (c >= 0x40 && c <= 0x7E) {
            vt_dispatch(c, &was);
            vt_state = VT_NORMAL;
        }
        con_cursor(was);
        return;
    }

    if (c == '\x1B') {
        vt_state = VT_ESC;
    } else if (c == '\r') {
        cur_col = 0;
    } else if (c == '\n') {
        newline();
    } else if (c == '\b') {
        if (cur_col > 0) {
            cur_col--;   /* from a pending wrap this erases the last column */
            console_text[cur_row][cur_col] = ' ';
            console_attr[cur_row][cur_col] = 0;
            draw_cell(cur_row, cur_col);
        }
    } else if (c == '\t') {
        int next = (cur_col + 4) & ~3;
        while (cur_col < next) {
            if (cur_col >= con_cols) { newline(); break; }
            console_text[cur_row][cur_col] = ' ';
            console_attr[cur_row][cur_col] = cur_attr;
            draw_cell(cur_row, cur_col);
            cur_col++;
        }
    } else {
        if (cur_col >= con_cols) newline();      /* wrap only when more text follows */
        console_text[cur_row][cur_col] = c;
        console_attr[cur_row][cur_col] = cur_attr;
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
    memset((void *)LCD_MEM, 0, LCD_STRIDE * LCD_H);
    for (int r = 0; r < con_rows; r++)
        for (int c = 0; c < con_cols; c++) draw_cell(r, c);
    con_cursor(was);
}
