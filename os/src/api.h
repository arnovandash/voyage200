/* The interface v200os gives to programs it runs (`run NAME`).
 *
 * A program is a V2X file (tools/mkv2x.py): code and data linked at address 0
 * plus a list of places that hold absolute addresses. The OS loads it into
 * free RAM, adds the load address at each of those places, clears its bss and
 * calls its entry point:
 *
 *     int v2x_main(const struct v2os_api *os, const char *arg);
 *
 * The return value is shown as "exit N" when it is not 0. Programs run in
 * supervisor mode on the OS stack, with interrupts on (the keyboard, the tick
 * and grayscale keep working).
 *
 * Only add fields at the end and bump V2OS_API_VERSION, so older programs keep
 * working; a program can check `os->version` and `os->size` for newer fields.
 */
#pragma once
#include <stdint.h>

#define V2OS_API_VERSION 2

struct v2os_api {
    uint16_t version;
    uint16_t size;                              /* sizeof(struct v2os_api) */

    /* console (40 x 16 text) */
    void (*putc)(char c);
    void (*puts)(const char *s);
    void (*hex)(uint32_t v, int digits);
    void (*dec)(uint32_t v);
    void (*clear)(void);
    void (*redraw)(void);                       /* repaint the text after drawing on the LCD */

    /* keyboard: key codes as in kbd.h (printable ASCII, '\n', '\b', 0x80+ arrows) */
    int (*getkey)(void);                        /* next key or -1, does not wait */
    int (*waitkey)(void);                       /* waits (CPU idles meanwhile) */

    /* time and screen */
    volatile uint32_t *ticks;                   /* 256 Hz since boot */
    volatile uint8_t *lcd;                      /* 240x128, 30 bytes per row, 1 = black */
    uint8_t *gray_light, *gray_dark;            /* grayscale planes, same layout as lcd */
    void (*gray_on)(void);                      /* shade = light + 2 * dark */
    void (*gray_off)(void);
    void (*idle)(void);                         /* sleep until the next interrupt */

    /* Files on the ESP32-C3, any length (split into 1 KB requests). Writing at
     * offset 0 replaces the file, at its size appends. Return 0 or a V2L status
     * (> 0, see docs/link-protocol.md) or a link error (< 0). */
    int (*file_read)(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got);
    int (*file_write)(const char *name, uint32_t off, const void *buf, uint32_t len);

    /* v2: hardware RTC (1 Hz) and VFS file descriptors (/home, /tmp, /mnt/pi, /dev) */
    uint32_t (*rtc_now)(void);
    void (*rtc_set)(uint32_t sec);
    int (*open)(const char *path, int flags);
    int (*close)(int fd);
    int (*read)(int fd, void *buf, uint32_t len);
    int (*write)(int fd, const void *buf, uint32_t len);
    int (*lseek)(int fd, int32_t off, int whence);
    int (*unlink)(const char *path);
};

#define V2X_ENTRY __attribute__((section(".text.entry"), used))
