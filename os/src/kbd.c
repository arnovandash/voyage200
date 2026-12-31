#include "kbd.h"
#include "hw.h"

volatile uint8_t kbd_mods;
volatile uint8_t kbd_matrix[10];
volatile uint8_t kbd_break;

static uint8_t last_scan[10];
static volatile uint8_t queue[16];
static volatile uint8_t q_head, q_tail;
static uint8_t rep_row, rep_bit, rep_code, rep_cnt;

#define REP_DELAY  48     /* ~375 ms at 128 Hz */
#define REP_PERIOD  8     /* ~62 ms (16 Hz) */

#define MOD_ROW 0
#define MOD_MASK 0x0F     /* row 0 bits 3-0: HAND, SHIFT, DIAMOND, 2ND */

/* Base layer, [row][bit] (matrix from TiEmu keyRowV200, bit = 7 - column). */
static const uint8_t base_map[10][8] = {
    /* bit:  0          1        2       3      4       5        6        7 */
    { 0,         0,       0,      0,     K_LEFT, K_UP,    K_RIGHT, K_DOWN },
    { 0,         'z',     's',    'w',   K_F8,   '1',     '2',     '3' },
    { 0,         'x',     'd',    'e',   K_F3,   '4',     '5',     '6' },
    { K_STO,     'c',     'f',    'r',   K_F7,   '7',     '8',     '9' },
    { ' ',       'v',     'g',    't',   K_F2,   '(',     ')',     ',' },
    { '/',       'b',     'h',    'y',   K_F6,   K_SIN,   K_COS,   K_TAN },
    { '^',       'n',     'j',    'u',   K_F1,   K_LN,    K_ENTER, 'p' },
    { '=',       'm',     'k',    'i',   K_F5,   K_CLEAR, K_APPS,  '*' },
    { K_BACKSPACE, K_THETA, 'l',  'o',   '+',    K_MODE,  K_ESC,   0 },
    { '-',       K_ENTER, 'a',    'q',   K_F4,   '0',     '.',     K_NEG },
};

/* 2ND layer: this OS's own choice of symbols (not yet matched to the key caps). */
static uint8_t second(uint8_t k)
{
    switch (k) {
        case 'q': return '?';  case 'w': return '!';  case 'r': return '@';
        case 't': return '#';  case 's': return '$';  case 'd': return '%';
        case 'h': return '&';  case 'x': return '\\'; case 'p': return '_';
        case 'k': return '|';  case 'm': return ';';  case 'l': return '"';
        case 'b': return '\''; case '.': return ':';  case ',': return '[';
        case '/': return ']';  case '(': return '{';  case ')': return '}';
        case '=': return '<';  case '^': return '>';  case '*': return '~';
        case '-': return '`';  case ' ': return '\t';
        default:  return k;
    }
}

static void push(uint8_t k)
{
    uint8_t next = (uint8_t)((q_head + 1) & 15);
    if (next != q_tail) { queue[q_head] = k; q_head = next; }
}

static inline void settle(void)
{
    __asm__ volatile("moveq #5,%%d0\n1: dbf %%d0,1b" ::: "d0");   /* about 70 cycles */
}

static uint8_t any_down;

void kbd_scan(void)
{
    uint8_t now[10];

    /* Idle shortcut: all rows at once; nothing down and nothing pending means
     * no per-row scan (one read instead of ten). */
    if (!any_down) {
        P_KEYMASK = 0;
        settle();
        uint8_t cols = P_KEYCOLS;
        P_KEYMASK = 0x3FF;
        if (cols == 0xFF) return;
    }
    any_down = 0;
    for (int r = 0; r < 10; r++) {
        P_KEYMASK = (uint16_t)(~(1u << r) & 0x3FF);
        settle();
        now[r] = (uint8_t)~P_KEYCOLS;
        any_down |= now[r] | last_scan[r] | kbd_matrix[r];
    }
    P_KEYMASK = 0x3FF;

    /* Debounce: act only on a state seen in two scans in a row. */
    for (int r = 0; r < 10; r++) {
        uint8_t stable = now[r];
        if (stable != last_scan[r]) { last_scan[r] = stable; continue; }
        uint8_t pressed = (uint8_t)(stable & ~kbd_matrix[r]);
        kbd_matrix[r] = stable;
        if (r == MOD_ROW) {
            kbd_mods = stable & MOD_MASK;
            pressed &= (uint8_t)~MOD_MASK;
        }
        for (int b = 0; pressed; b++, pressed >>= 1) {
            if (!(pressed & 1)) continue;
            uint8_t k = base_map[r][b];
            if (!k) continue;
            uint8_t mods = kbd_matrix[MOD_ROW] & MOD_MASK;
            if (mods & 0x02) {                                                 /* DIAMOND = Ctrl */
                if (k >= 'a' && k <= 'z') k = (uint8_t)(k - 'a' + 1);
                if (k == 0x03) kbd_break = 1;
            } else if ((mods & 0x04) && k >= 'a' && k <= 'z') {                /* SHIFT */
                k = (uint8_t)(k - 32);
            } else if (mods & 0x01) {                                          /* 2ND */
                k = second(k);
            }
            push(k);
            rep_row = (uint8_t)r;
            rep_bit = (uint8_t)b;
            rep_code = k;
            rep_cnt = 0;
        }
    }

    if (rep_code) {
        if (kbd_matrix[rep_row] & (uint8_t)(1u << rep_bit)) {
            if (++rep_cnt >= REP_DELAY) {
                push(rep_code);
                rep_cnt = REP_DELAY - REP_PERIOD;
            }
        } else {
            rep_code = 0;
        }
    }
}

int kbd_get(void)
{
    if (q_tail == q_head) return -1;
    uint8_t k = queue[q_tail];
    q_tail = (uint8_t)((q_tail + 1) & 15);
    return k;
}
