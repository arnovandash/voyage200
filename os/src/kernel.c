/* v200os: minimal OS for the TI Voyage 200. Phase 2 skeleton: console,
 * keyboard, timer tick, low-power idle and a small command shell. */
#include "console.h"
#include "hw.h"
#include "irq.h"
#include "kbd.h"
#include "lib.h"
#include "gray.h"
#include "link.h"
#include "file.h"
#include "exec.h"
#include "flashfs.h"
#include "ramfs.h"
#include "rtc.h"
#include "vfs.h"

#define OS_NAME "v200os 0.5"

extern char _image_end[], _bss_end[], _data_start[];

static char line[CON_MAX_COLS];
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
    con_puts("help about uptime date clear off gray font [40|60]\n"
             "pwd  cd [DIR]  ls [DIR]  mkfs\n"
             "cat PATH  put PATH TEXT  save PATH ADDR LEN  rm PATH\n"
             "run PATH [ARG]  mem ADDR [LEN]  poke ADDR BYTE\n"
             "link [wire|engine]  ping [N]  info\n");
}

static void cmd_date(int argc, char **argv)
{
    uint32_t s;
    if (argc > 1) {
        if (!parse_dec(argv[1], &s)) { con_puts("usage: date [SEC]\n"); return; }
        rtc_set(s);
    }
    con_dec(rtc_now());
    con_putc('\n');
}

static void cmd_pwd(void)
{
    con_puts(vfs_getcwd());
    con_putc('\n');
}

static void cmd_cd(int argc, char **argv)
{
    const char *target = argc > 1 ? argv[1] : "/home";
    if (vfs_chdir(target) != VFS_OK) {
        con_puts("cd: no such directory\n");
    }
}

static void list_cb(const char *name, uint32_t size, void *ctx)
{
    (void)ctx;
    con_puts(name);
    con_putc(' ');
    con_dec(size);
    con_putc('\n');
}

static void cmd_mkfs(void)
{
    if (ffs_format() == FFS_OK) con_puts("formatted /home\n");
    else con_puts("mkfs: error\n");
}

static void cmd_font(int argc, char **argv)
{
    if (argc < 2) {
        con_puts(con_mode == CON_MODE_60x21 ? "font: 60x21 (4x6)\n" : "font: 40x16 (6x8)\n");
        return;
    }
    if (!strcmp(argv[1], "40")) con_set_mode(CON_MODE_40x16);
    else if (!strcmp(argv[1], "60")) con_set_mode(CON_MODE_60x21);
    else con_puts("usage: font [40|60]\n");
}

static void cmd_about(void)
{
    con_puts(OS_NAME "  68000 @ 12 MHz, 256 KB RAM\n");
    con_puts("code $212088-$"); con_hex((uint32_t)(uintptr_t)_image_end, 6);
    con_puts("\ndata $"); con_hex((uint32_t)(uintptr_t)_data_start, 6);
    con_puts("-$"); con_hex((uint32_t)(uintptr_t)_bss_end, 6);
    con_puts("\nprograms $"); con_hex(exec_area_start(), 6);
    con_puts("-$"); con_hex(exec_area_end() - 1, 6); con_putc('\n');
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

/* Grayscale test card: four bands (white, light, dark, black), a frame and a
 * gradient of checkerboards, until a key is pressed. */
static void cmd_gray(void)
{
    /* Three row patterns, built once: bands, reversed bands, black. */
    uint8_t light[3][LCD_STRIDE], dark[3][LCD_STRIDE];
    for (int k = 0; k < 3; k++)
        for (int xb = 0; xb < LCD_STRIDE; xb++) {
            uint8_t l = 0, d = 0;
            for (int bit = 0; bit < 8; bit++) {
                int shade = (xb * 8 + bit) / 60;                 /* 4 bands of 60 px */
                if (k == 1) shade = 3 - shade;
                if (k == 2) shade = 3;
                if (shade & 1) l |= (uint8_t)(0x80 >> bit);
                if (shade & 2) d |= (uint8_t)(0x80 >> bit);
            }
            light[k][xb] = l;
            dark[k][xb] = d;
        }
    for (int y = 0; y < LCD_H; y++) {
        int k = (y < 4 || y >= LCD_H - 4) ? 2 : (y >= 52 && y < 76) ? 1 : 0;
        memcpy(GRAY_LIGHT + y * LCD_STRIDE, light[k], LCD_STRIDE);
        memcpy(GRAY_DARK + y * LCD_STRIDE, dark[k], LCD_STRIDE);
    }
    uint32_t f0 = gray_frames;
    gray_on();
    while (kbd_get() < 0) cpu_idle();
    gray_off();
    con_redraw();
    con_puts("gray: "); con_dec(gray_frames - f0); con_puts(" frames\n");
}

static uint8_t buf[V2L_MAX];

static void link_status(int r)
{
    if (r < 0) { con_puts("link: "); con_puts(v2l_error(r)); con_putc('\n'); }
    else if (r > 0) { con_puts("device error "); con_dec((uint32_t)r); con_puts(": "); }
}

static void print_text(const uint8_t *p, uint16_t n)
{
    for (uint16_t i = 0; i < n; i++) {
        char c = (char)p[i];
        con_putc(c == '\n' || c == '\r' || c == '\t' || c == '\x1B' || (c >= 0x20 && c < 0x7F) ? c : '.');
    }
}

static void cmd_link(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "wire")) link_set_mode(LINK_WIRE);
    else if (argc > 1 && !strcmp(argv[1], "engine")) link_set_mode(LINK_ENGINE);
    else if (argc > 1) { con_puts("usage: link [wire|engine]\n"); return; }
    con_puts(link_mode() == LINK_WIRE ? "link: wire mode ($60000E)\n" : "link: engine mode ($60000F)\n");
}

static void cmd_ping(int argc, char **argv)
{
    static uint8_t req[V2L_MAX];
    uint32_t n = 16;
    if (argc > 1 && (!parse_dec(argv[1], &n) || n > V2L_MAX)) { con_puts("usage: ping [0-1024]\n"); return; }
    for (uint32_t i = 0; i < n; i++) req[i] = (uint8_t)(i * 7 + 1);
    uint16_t got;
    uint32_t t0 = ticks;
    int r = v2l_call(V2L_PING, req, (uint16_t)n, buf, V2L_MAX, &got);
    uint32_t dt = ticks - t0;
    if (r) { link_status(r); if (r > 0) { print_text(buf, got); con_putc('\n'); } return; }
    if (got != n || memcmp(req, buf, n)) { con_puts("ping: echo differs\n"); return; }
    uint32_t ms = dt * 1000 / TICK_HZ;
    con_puts("ping "); con_dec(n); con_puts(" B ok, "); con_dec(ms); con_puts(" ms");
    if (ms) { con_puts(", "); con_dec((n + 6) * 2 * 1000 / ms); con_puts(" B/s"); }
    con_putc('\n');
}

static void cmd_simple(uint8_t cmd)
{
    uint16_t got;
    int r = v2l_call(cmd, 0, 0, buf, V2L_MAX, &got);
    link_status(r);
    if (r >= 0) print_text(buf, got);
    if (r >= 0 && (!got || buf[got - 1] != '\n')) con_putc('\n');
}

static void vfs_status(int r)
{
    if (r <= -200 && r > -300) { con_puts("device error "); con_dec((uint32_t)(-200 - r)); con_putc('\n'); }
    else if (r == VFS_ENOENT) con_puts("no such file\n");
    else if (r == VFS_EINVAL) con_puts("invalid path\n");
    else if (r == VFS_ENOSPC) con_puts("no space\n");
    else if (r == VFS_EROFS) con_puts("read-only\n");
    else if (r <= VFS_EIO) { con_puts("vfs error "); con_dec((uint32_t)(-r)); con_putc('\n'); }
    else if (r < 0) { con_puts("link: "); con_puts(v2l_error(r)); con_putc('\n'); }
    else if (r > 0) { con_puts("device error "); con_dec((uint32_t)r); con_putc('\n'); }
}

static void cmd_ls(int argc, char **argv)
{
    char abs[VFS_PATH_MAX];
    const char *path = argc > 1 ? argv[1] : vfs_getcwd();
    if (vfs_resolve(path, abs, sizeof abs) != VFS_OK) { con_puts("ls: invalid path\n"); return; }
    if (!strcmp(abs, "/")) { con_puts("bin  dev  home  mnt  tmp\n"); return; }
    if (!strcmp(abs, "/mnt")) { con_puts("pi\n"); return; }
    if (!strcmp(abs, "/dev")) { con_puts("null  tty\n"); return; }
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    if (m == VFS_MNT_BIN) { con_puts("help about uptime date clear off gray font pwd cd ls cat put save rm run mkfs\n"); return; }
    if (m == VFS_MNT_HOME) { ffs_list(list_cb, 0); return; }
    if (m == VFS_MNT_TMP) { ramfs_list(list_cb, 0); return; }
    if (m == VFS_MNT_PI) { cmd_simple(V2L_LIST); return; }
    con_puts("ls: no such directory\n");
}

static void cmd_cat(int argc, char **argv)
{
    if (argc < 2) { con_puts("usage: cat PATH\n"); return; }
    char abs[VFS_PATH_MAX];
    if (vfs_resolve(argv[1], abs, sizeof abs) != VFS_OK) { vfs_status(VFS_EINVAL); return; }
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    if (m == VFS_MNT_PI) {
        static uint8_t req[6 + 32];
        size_t nl = strlen(rel);
        if (!nl || nl > 32) { con_puts("cat: name too long\n"); return; }
        for (uint32_t off = 0;; ) {
            req[0] = (uint8_t)(off >> 24); req[1] = (uint8_t)(off >> 16);
            req[2] = (uint8_t)(off >> 8);  req[3] = (uint8_t)off;
            req[4] = V2L_MAX >> 8; req[5] = V2L_MAX & 0xFF;
            memcpy(req + 6, rel, nl);
            uint16_t got;
            int r = v2l_call(V2L_READ, req, (uint16_t)(6 + nl), buf, V2L_MAX, &got);
            if (r) { link_status(r); if (r > 0) { print_text(buf, got); con_putc('\n'); } return; }
            print_text(buf, got);
            off += got;
            if (got < V2L_MAX) break;
        }
        return;
    }
    int fd = vfs_open(abs, VFS_O_RDONLY);
    if (fd < 0) { vfs_status(fd); return; }
    for (;;) {
        int got = vfs_read(fd, buf, V2L_MAX);
        if (got < 0) { vfs_status(got); break; }
        if (got == 0) break;
        print_text(buf, (uint16_t)got);
    }
    vfs_close(fd);
}

/* put PATH TEXT: TEXT is the rest of the line, written with a newline. */
static void cmd_put(int argc, char **argv, char *end)
{
    if (argc < 3) { con_puts("usage: put PATH TEXT\n"); return; }
    for (char *p = argv[2]; p < end; p++) if (!*p) *p = ' ';   /* undo split */
    *end = '\n';
    int r = vfs_write_all(argv[1], argv[2], (uint32_t)(end + 1 - argv[2]));
    *end = 0;
    if (r) vfs_status(r);
}

static void cmd_save(int argc, char **argv)
{
    uint32_t addr, len;
    if (argc < 4 || !parse_hex(argv[2], &addr) || !parse_hex(argv[3], &len) || len > 0x40000) {
        con_puts("usage: save PATH ADDR LEN (hex)\n");
        return;
    }
    uint32_t t0 = ticks;
    int r = vfs_write_all(argv[1], (const void *)(uintptr_t)addr, len);
    if (r) { vfs_status(r); return; }
    uint32_t ms = (ticks - t0) * 1000 / TICK_HZ;
    con_puts("saved "); con_dec(len); con_puts(" B in "); con_dec(ms); con_puts(" ms\n");
}

static void cmd_rm(int argc, char **argv)
{
    if (argc < 2) { con_puts("usage: rm PATH\n"); return; }
    int r = vfs_unlink(argv[1]);
    if (r) vfs_status(r);
}

static void cmd_run(int argc, char **argv)
{
    if (argc < 2) { con_puts("usage: run PATH [ARG]\n"); return; }
    int r = exec_load(argv[1]);
    if (r == EXEC_EFORMAT || r == EXEC_EBIG) { con_puts("run: "); con_puts(exec_error(r)); con_putc('\n'); return; }
    if (r) { vfs_status(r); return; }
    r = exec_run(argc > 2 ? argv[2] : "");
    if (r == EXEC_EABORT) {
        con_puts("interrupted\n");
    } else if (r) {
        con_puts("exit ");
        if (r < 0) { con_putc('-'); r = -r; }
        con_dec((uint32_t)r); con_putc('\n');
    }
}

static void run(char *s)
{
    char *argv[8];
    char *end = s + strlen(s);
    int argc = split(s, argv, 8);
    if (!argc) return;
    if (!strcmp(argv[0], "help")) cmd_help();
    else if (!strcmp(argv[0], "about")) cmd_about();
    else if (!strcmp(argv[0], "uptime")) cmd_uptime();
    else if (!strcmp(argv[0], "date")) cmd_date(argc, argv);
    else if (!strcmp(argv[0], "pwd")) cmd_pwd();
    else if (!strcmp(argv[0], "cd")) cmd_cd(argc, argv);
    else if (!strcmp(argv[0], "mkfs")) cmd_mkfs();
    else if (!strcmp(argv[0], "clear")) con_clear();
    else if (!strcmp(argv[0], "font")) cmd_font(argc, argv);
    else if (!strcmp(argv[0], "mem")) cmd_mem(argc, argv);
    else if (!strcmp(argv[0], "poke")) cmd_poke(argc, argv);
    else if (!strcmp(argv[0], "off")) cmd_off();
    else if (!strcmp(argv[0], "gray")) cmd_gray();
    else if (!strcmp(argv[0], "link")) cmd_link(argc, argv);
    else if (!strcmp(argv[0], "ping")) cmd_ping(argc, argv);
    else if (!strcmp(argv[0], "info")) cmd_simple(V2L_INFO);
    else if (!strcmp(argv[0], "ls")) cmd_ls(argc, argv);
    else if (!strcmp(argv[0], "cat")) cmd_cat(argc, argv);
    else if (!strcmp(argv[0], "put")) cmd_put(argc, argv, end);
    else if (!strcmp(argv[0], "save")) cmd_save(argc, argv);
    else if (!strcmp(argv[0], "rm")) cmd_rm(argc, argv);
    else if (!strcmp(argv[0], "run")) cmd_run(argc, argv);
    else { con_puts(argv[0]); con_puts(": unknown (try help)\n"); }
}

static void prompt(void) { con_puts("> "); line_len = 0; }

void kmain(void)
{
    con_init();
    vfs_init();
    link_set_mode(LINK_WIRE);
    P_LCD_POWER |= 0x02;             /* screen on */
    irq_enable();
    con_puts(OS_NAME " for the TI Voyage 200\n");
    con_puts("type help\n");
    prompt();
    con_cursor(1);

    for (;;) {
        int k = kbd_get();
        if (k < 0) { cpu_idle(); continue; }
        if (k == 0x03) {
            kbd_break = 0;
            con_puts("^C\n");
            prompt();
        } else if (k == K_ENTER) {
            con_putc('\n');
            line[line_len] = 0;
            run(line);
            prompt();
        } else if (k == K_BACKSPACE) {
            if (line_len) { line_len--; con_putc('\b'); }
        } else if (k == K_CLEAR) {
            while (line_len) { line_len--; con_putc('\b'); }
        } else if (k >= 0x20 && k < 0x7F && line_len < con_cols - 3) {
            line[line_len++] = (char)k;
            con_putc((char)k);
        }
    }
}
