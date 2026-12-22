/* Freestanding helpers (GCC may also emit calls to memcpy/memset/memmove). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);

bool parse_dec(const char *s, uint32_t *out);
bool parse_hex(const char *s, uint32_t *out);   /* optional "$" or "0x" prefix */
