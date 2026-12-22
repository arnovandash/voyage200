#include "gray.h"
#include "hw.h"

uint8_t gray_light[GRAY_PLANE] __attribute__((aligned(4)));
uint8_t gray_dark[GRAY_PLANE] __attribute__((aligned(4)));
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
    gray_copy(phase == 0 ? gray_light : gray_dark);
    gray_frames++;
}

void gray_pixel(int x, int y, int shade)
{
    int i = y * LCD_STRIDE + (x >> 3);
    uint8_t m = (uint8_t)(0x80 >> (x & 7));
    if (shade & 1) gray_light[i] |= m; else gray_light[i] &= (uint8_t)~m;
    if (shade & 2) gray_dark[i] |= m;  else gray_dark[i] &= (uint8_t)~m;
}
