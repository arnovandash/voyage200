/* Files on the ESP32-C3 through V2L (READ, WRITE, DELETE). Lengths can be
 * anything: requests are split into chunks of at most 1 KB.
 * Return 0, a V2L status (> 0) or a link error (< 0, see link.h). */
#pragma once
#include <stdint.h>

#define FILE_NAME_MAX 32

/* Reads up to len bytes at off; *got is shorter than len only at the end of the file. */
int file_read(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got);

/* Writes len bytes at off: off 0 replaces the file, off == its size appends. */
int file_write(const char *name, uint32_t off, const void *buf, uint32_t len);

int file_delete(const char *name);
