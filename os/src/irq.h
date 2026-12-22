#pragma once
#include <stdint.h>

extern volatile uint32_t ticks;        /* 256 Hz since boot */
extern volatile uint8_t on_pressed;    /* set by the ON key interrupt */
