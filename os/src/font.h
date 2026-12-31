#pragma once
#include <stdint.h>

/* Printable ASCII 0x20-0x7E, 8 rows each (row 8 = descenders), bits 4-0 = pixels left to right. */
extern const uint8_t font5x7[95][8];

/* Printable ASCII 0x20-0x7E, 6 rows each (4x6 cell), bits 3-1 = pixels left to right. */
extern const uint8_t font4x6[95][6];
