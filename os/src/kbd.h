/* Keyboard: the 10x8 matrix is scanned from the 256 Hz tick (every 2nd tick),
 * debounced over two scans, and key presses go into a small queue. */
#pragma once
#include <stdint.h>

/* Key codes: printable ASCII as itself, plus these. */
enum {
    K_ENTER = '\n', K_BACKSPACE = '\b', K_ESC = 0x1B,
    K_UP = 0x80, K_DOWN, K_LEFT, K_RIGHT,
    K_F1 = 0x90, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8,
    K_CLEAR = 0xA0, K_MODE, K_APPS, K_STO, K_SIN, K_COS, K_TAN, K_LN, K_THETA, K_NEG,
};

/* Modifier state is also exported: bit 0 2ND, 1 DIAMOND, 2 SHIFT, 3 HAND. */
extern volatile uint8_t kbd_mods;
extern volatile uint8_t kbd_matrix[10];     /* last stable scan, 1 = down */
extern volatile uint8_t kbd_break;          /* set when DIAMOND+C (Ctrl-C) is pressed */

void kbd_scan(void);        /* from the tick interrupt */
int kbd_get(void);          /* next key code, or -1 */
