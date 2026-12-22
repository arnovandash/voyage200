/* v200os: minimal OS for the TI Voyage 200. Phase 2 skeleton: console,
 * keyboard, timer tick, low-power idle and a small command shell. */
#include "console.h"
#include "hw.h"
#include "irq.h"
#include "kbd.h"
#include "lib.h"

#define OS_NAME "v200os 0.1"

extern char _image_end[], _bss_end[], _data_start[];

static char line[CON_COLS];
static int line_len;

static int split(char *s, char **argv, int max)
{
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') *s++ = 0;
        if (!*s) break;
        argv[n++] = s;
        while (*s && *s != ' ') s++;
    }
    return n;
}

static void cmd_help(void)
{
    con_puts("help about uptime clear off\n"
             "mem ADDR [LEN]   poke ADDR BYTE\n");
}

static void cmd_about(void)
{
    con_puts(OS_NAME "  68000 @ 12 MHz, 256 KB RAM\n");
    con_puts("code $212088-$"); con_hex((uint32_t)(uintptr_t)_image_end, 6);
    con_puts("\ndata $"); con_hex((uint32_t)(uintptr_t)_data_start, 6);
    con_puts("-$"); con_hex((uint32_t)(uintptr_t)_bss_end, 6);
    con_puts(", free to $03FFFF\n");
}

static void cmd_uptime(void)
{
    uint32_t t = ticks;
    con_puts("up "); con_dec(t / TICK_HZ); con_putc('.');
    uint32_t frac = (t % TICK_HZ) * 100 / TICK_HZ;
    if (frac < 10) con_putc('0');
    con_dec(frac);
    con_puts(" s ("); con_dec(t); con_puts(" ticks)\n");
}

static void cmd_mem(int argc, char **argv)
{
    uint32_t addr, len = 32;
    if (argc < 2 || !parse_hex(argv[1], &addr) || (argc > 2 && !parse_hex(argv[2], &len))) {
        con_puts("usage: mem ADDR [LEN] (hex)\n");
        return;
    }
    if (len > 0x80) len = 0x80;
    for (uint32_t i = 0; i < len; i += 8) {
        con_hex(addr + i, 6); con_putc(':');
        for (uint32_t j = i; j < i + 8 && j < len; j++) {
            con_putc(' ');
            con_hex(*(volatile uint8_t *)(uintptr_t)(addr + j), 2);
        }
        con_putc('\n');
    }
}

static void cmd_poke(int argc, char **argv)
{
    uint32_t addr, val;
    if (argc < 3 || !parse_hex(argv[1], &addr) || !parse_hex(argv[2], &val)) {
        con_puts("usage: poke ADDR BYTE (hex)\n");
        return;
    }
    *(volatile uint8_t *)(uintptr_t)addr = (uint8_t)val;
}

static void cmd_off(void)
{
    con_puts("off: press ON to wake\n");
    P_LCD_POWER &= (uint8_t)~0x02;   /* screen off */
    on_pressed = 0;
    P_ONKEY = 0;                     /* AI6 must be acknowledged before sleeping */
    P_SLEEP = 0;                     /* OSC1 stops; only the ON key (level 6) wakes */
    P_LCD_POWER |= 0x02;
    con_puts("awake\n");
}

static void run(char *s)
{
    char *argv[4];
    int argc = split(s, argv, 4);
    if (!argc) return;
    if (!strcmp(argv[0], "help")) cmd_help();
    else if (!strcmp(argv[0], "about")) cmd_about();
    else if (!strcmp(argv[0], "uptime")) cmd_uptime();
    else if (!strcmp(argv[0], "clear")) con_clear();
    else if (!strcmp(argv[0], "mem")) cmd_mem(argc, argv);
    else if (!strcmp(argv[0], "poke")) cmd_poke(argc, argv);
    else if (!strcmp(argv[0], "off")) cmd_off();
    else { con_puts(argv[0]); con_puts(": unknown (try help)\n"); }
}

static void prompt(void) { con_puts("> "); line_len = 0; }

void kmain(void)
{
    con_init();
    P_LCD_POWER |= 0x02;             /* screen on */
    irq_enable();
    con_puts(OS_NAME " for the TI Voyage 200\n");
    con_puts("type help\n");
    prompt();
    con_cursor(1);

    for (;;) {
        int k = kbd_get();
        if (k < 0) { cpu_idle(); continue; }
        if (k == K_ENTER) {
            con_putc('\n');
            line[line_len] = 0;
            run(line);
            prompt();
        } else if (k == K_BACKSPACE) {
            if (line_len) { line_len--; con_putc('\b'); }
        } else if (k == K_CLEAR) {
            while (line_len) { line_len--; con_putc('\b'); }
        } else if (k >= 0x20 && k < 0x7F && line_len < CON_COLS - 3) {
            line[line_len++] = (char)k;
            con_putc((char)k);
        }
    }
}
