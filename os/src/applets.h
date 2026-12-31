/* XIP Applet table and stdout helpers (all write to fd 1 for redirection/pipes). */
#pragma once
#include <stdint.h>

#define OS_NAME "v200os 0.8"

struct applet {
    const char *name;
    int (*fn)(int argc, char **argv);
};

extern const struct applet applets[];
extern const int applet_count;

const struct applet *applet_find(const char *name);

/* Stdout (fd 1) helpers so every applet works with >, >>, and |. */
void out_putc(char c);
void out_puts(const char *s);
void out_dec(uint32_t v);
void out_hex(uint32_t v, int digits);
void vfs_status(int r);

/* Raw unsplit tail for `put PATH TEXT` (preserves multiple spaces). */
extern const char *shell_put_tail;
