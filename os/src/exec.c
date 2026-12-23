#include "exec.h"
#include "api.h"
#include "console.h"
#include "file.h"
#include "gray.h"
#include "hw.h"
#include "irq.h"
#include "kbd.h"
#include "lib.h"

/* V2X header, all big-endian (tools/mkv2x.py writes it). */
#define V2X_HEADER 20
#define STACK_RESERVE 0x2000            /* keep 8 KB below $40000 for the stack */

extern char _bss_end[];

uint32_t exec_area_start(void) { return ((uint32_t)(uintptr_t)_bss_end + 3) & ~3u; }
uint32_t exec_area_end(void) { return 0x40000 - STACK_RESERVE; }

static uint8_t *base;                   /* first byte of the image, 0 if nothing loaded */
static uint32_t entry_off;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

int exec_load(const char *name)
{
    uint8_t *area = (uint8_t *)(uintptr_t)exec_area_start();
    uint32_t room = exec_area_end() - exec_area_start();
    uint32_t size;
    base = 0;
    int r = file_read(name, 0, area, room, &size);
    if (r) return r;
    if (size == room) return EXEC_EBIG;
    if (size < V2X_HEADER || memcmp(area, "V2X\1", 4)) return EXEC_EFORMAT;

    uint32_t image = be32(area + 4), bss = be32(area + 8);
    uint32_t entry = be32(area + 12), nrel = be32(area + 16);
    if ((image | entry) & 1 || entry >= image || nrel > image / 4 ||
        size != V2X_HEADER + image + 4 * nrel)
        return EXEC_EFORMAT;
    if (V2X_HEADER + image + bss > room) return EXEC_EBIG;

    /* Add the load address wherever the program holds an absolute address.
     * The table sits right after the image, where bss will be cleared next. */
    uint8_t *img = area + V2X_HEADER;
    const uint8_t *rel = img + image;
    for (uint32_t i = 0; i < nrel; i++) {
        uint32_t off = be32(rel + 4 * i);
        if (off & 1 || off > image - 4) return EXEC_EFORMAT;
        uint32_t *p = (uint32_t *)(img + off);
        *p += (uint32_t)(uintptr_t)img;
    }
    memset(img + image, 0, bss);
    base = img;
    entry_off = entry;
    return 0;
}

static int wait_key(void)
{
    int k;
    while ((k = kbd_get()) < 0) cpu_idle();
    return k;
}

static void idle(void) { cpu_idle(); }

static const struct v2os_api api = {
    .version = V2OS_API_VERSION,
    .size = sizeof(struct v2os_api),
    .putc = con_putc,
    .puts = con_puts,
    .hex = con_hex,
    .dec = con_dec,
    .clear = con_clear,
    .redraw = con_redraw,
    .getkey = kbd_get,
    .waitkey = wait_key,
    .ticks = &ticks,
    .lcd = LCD_MEM,
    .gray_light = gray_light,
    .gray_dark = gray_dark,
    .gray_on = gray_on,
    .gray_off = gray_off,
    .idle = idle,
    .file_read = file_read,
    .file_write = file_write,
};

int exec_run(const char *arg)
{
    if (!base) return -1;
    int (*main)(const struct v2os_api *, const char *) =
        (int (*)(const struct v2os_api *, const char *))(void *)(base + entry_off);
    con_cursor(0);
    int r = main(&api, arg ? arg : "");
    gray_off();                         /* in case the program left grayscale on */
    con_redraw();                       /* and in case it drew over the text */
    con_cursor(1);
    return r;
}

const char *exec_error(int e)
{
    switch (e) {
        case EXEC_EFORMAT: return "not a V2X program";
        case EXEC_EBIG:    return "too big for free RAM";
        default:           return "error";
    }
}
