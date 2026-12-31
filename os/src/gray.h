/* 4-shade grayscale on HW2. The LCD controller keeps its own copy of the
 * screen, filled by snooping writes to the $4C00 window, so the two planes are
 * copied into the window in turn, one per LCD frame (frame starts are seen by
 * polling $70001D:7 from the 256 Hz tick): light plane 1 frame in 3, dark
 * plane 2 frames in 3. Shade = light + 2 * dark (0 white .. 3 black).
 * Cost: one 3840-byte copy per frame, about 14% of the CPU at 90 Hz.
 *
 * The two 3840-byte planes live at fixed addresses at the top of the exec area
 * (just below STACK_RESERVE at $3E000), saving 7.6 KB of resident kernel .bss. */
#pragma once
#include <stdint.h>

#define GRAY_PLANE      3840
#define GRAY_LIGHT_ADDR 0x3C200u
#define GRAY_DARK_ADDR  0x3D100u

#define GRAY_LIGHT ((uint8_t *)(uintptr_t)GRAY_LIGHT_ADDR)
#define GRAY_DARK  ((uint8_t *)(uintptr_t)GRAY_DARK_ADDR)

extern volatile uint32_t gray_frames;

void gray_on(void);
void gray_off(void);
void gray_tick(void);          /* from the tick interrupt */
void gray_pixel(int x, int y, int shade);
void gray_copy(const void *plane);
