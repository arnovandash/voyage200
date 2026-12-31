#include "gray.h"
#include "hw.h"

volatile uint32_t gray_frames;
static volatile uint8_t active, phase, last_toggle;

void gray_on(void)
{
    last_toggle = P_LCD_POWER & 0x80;
    phase = 0;
    active = 1;
}

void gray_off(void) { active = 0; }

void gray_tick(void)
{
    if (!active) return;
    uint8_t t = P_LCD_POWER & 0x80;     /* toggles at every LCD frame start */
    if (t == last_toggle) return;
    last_toggle = t;
    phase = (uint8_t)(phase == 2 ? 0 : phase + 1);
    gray_copy(phase == 0 ? GRAY_LIGHT : GRAY_DARK);
    gray_frames++;
}

void gray_pixel(int x, int y, int shade)
{
    int i = y * LCD_STRIDE + (x >> 3);
    uint8_t m = (uint8_t)(0x80 >> (x & 7));
    if (shade & 1) GRAY_LIGHT[i] |= m; else GRAY_LIGHT[i] &= (uint8_t)~m;
    if (shade & 2) GRAY_DARK[i] |= m;  else GRAY_DARK[i] &= (uint8_t)~m;
}
