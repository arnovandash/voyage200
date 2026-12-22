/* 4-shade grayscale on HW2. The LCD controller keeps its own copy of the
 * screen, filled by snooping writes to the $4C00 window, so the two planes are
 * copied into the window in turn, one per LCD frame (frame starts are seen by
 * polling $70001D:7 from the 256 Hz tick): light plane 1 frame in 3, dark
 * plane 2 frames in 3. Shade = light + 2 * dark (0 white .. 3 black).
 * Cost: one 3840-byte copy per frame, about 14% of the CPU at 90 Hz. */
#pragma once
#include <stdint.h>

#define GRAY_PLANE 3840

extern uint8_t gray_light[GRAY_PLANE], gray_dark[GRAY_PLANE];
extern volatile uint32_t gray_frames;

void gray_on(void);
void gray_off(void);
void gray_tick(void);          /* from the tick interrupt */
void gray_pixel(int x, int y, int shade);
void gray_copy(const void *plane);
