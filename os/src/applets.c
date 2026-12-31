#include "applets.h"
#include "console.h"
#include "exec.h"
#include "file.h"
#include "flash.h"
#include "flashfs.h"
#include "gray.h"
#include "hw.h"
#include "irq.h"
#include "kbd.h"
#include "lib.h"
#include "link.h"
#include "ramfs.h"
#include "rtc.h"
#include "vfs.h"
#include "vi.h"
#include "as68k.h"
#include "cc.h"

extern char _image_end[], _bss_end[], _data_start[];

const char *shell_put_tail;
static uint8_t io_buf[V2L_MAX];

void out_putc(char c) { vfs_write(1, &c, 1); }
void out_puts(const char *s) { vfs_write(1, s, (uint32_t)strlen(s)); }

void out_hex(uint32_t v, int digits)
{
    for (int i = digits - 1; i >= 0; i--)
        out_putc("0123456789ABCDEF"[(v >> (i * 4)) & 15]);
}

void out_dec(uint32_t v)
{
    char b[11];
    int n = 0;
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) out_putc(b[--n]);
}

static void print_text(const uint8_t *p, uint16_t n)
{
    for (uint16_t i = 0; i < n; i++) {
        char c = (char)p[i];
        out_putc(c == '\n' || c == '\r' || c == '\t' || c == '\x1B' || (c >= 0x20 && c < 0x7F) ? c : '.');
    }
}

static void link_status(int r)
{
    if (r < 0) { out_puts("link: "); out_puts(v2l_error(r)); out_putc('\n'); }
    else if (r > 0) { out_puts("device error "); out_dec((uint32_t)r); out_puts(": "); }
}

void vfs_status(int r)
{
    if (r <= -200 && r > -300) { out_puts("device error "); out_dec((uint32_t)(-200 - r)); out_putc('\n'); }
    else if (r == VFS_ENOENT) out_puts("no such file\n");
    else if (r == VFS_EINVAL) out_puts("invalid path\n");
    else if (r == VFS_ENOSPC) out_puts("no space\n");
    else if (r == VFS_EROFS) out_puts("read-only\n");
    else if (r <= VFS_EIO) { out_puts("vfs error "); out_dec((uint32_t)(-r)); out_putc('\n'); }
    else if (r < 0) { out_puts("link: "); out_puts(v2l_error(r)); out_putc('\n'); }
    else if (r > 0) { out_puts("device error "); out_dec((uint32_t)r); out_putc('\n'); }
}

static int cmd_help(int argc, char **argv)
{
    (void)argc; (void)argv;
    out_puts("help about uname free df uptime date clear off gray font\n"
             "pwd cd ls mkfs echo cat head tail grep wc hexdump\n"
             "cp mv rm put save run vi as cc mem poke link ping info\n");
    return 0;
}

static int cmd_uname(int argc, char **argv)
{
    (void)argc; (void)argv;
    out_puts(OS_NAME " m68k Voyage200\n");
    return 0;
}

static int cmd_about(int argc, char **argv)
{
    (void)argc; (void)argv;
    out_puts(OS_NAME "  68000 @ 12 MHz, 256 KB RAM\n");
    out_puts("code $212088-$"); out_hex((uint32_t)(uintptr_t)_image_end, 6);
    out_puts("\ndata $"); out_hex((uint32_t)(uintptr_t)_data_start, 6);
    out_puts("-$"); out_hex((uint32_t)(uintptr_t)_bss_end, 6);
    out_puts("\nprograms $"); out_hex(exec_area_start(), 6);
    out_puts("-$"); out_hex(exec_area_end() - 1, 6); out_putc('\n');
    return 0;
}

static int cmd_free(int argc, char **argv)
{
    (void)argc; (void)argv;
    uint32_t kern = (uint32_t)(uintptr_t)_bss_end - (uint32_t)(uintptr_t)_data_start;
    uint32_t arena = exec_area_end() - exec_area_start();
    uint32_t stack = 0x40000u - exec_area_end();
    out_puts("kernel "); out_dec(kern); out_puts(" B\n");
    out_puts("arena  "); out_dec(arena); out_puts(" B\n");
    out_puts("stack  "); out_dec(stack); out_puts(" B\n");
    return 0;
}

static int cmd_df(int argc, char **argv)
{
    (void)argc; (void)argv;
    uint32_t nf, nb, us;
    ffs_stats(&nf, &nb, &us);
    uint32_t total_kb = (FLASH_FS_SECTORS * FLASH_SECTOR_SIZE) / 1024;
    uint32_t used_kb = (us * FLASH_SECTOR_SIZE) / 1024;
    out_puts("/home "); out_dec(nf); out_puts(" files "); out_dec(nb); out_puts(" B (");
    out_dec(total_kb - used_kb); out_puts(" KB free)\n");
    uint32_t ts, tb;
    ramfs_stats(&ts, &tb);
    out_puts("/tmp  "); out_dec(ts); out_putc('/'); out_dec(RAMFS_SLOTS);
    out_puts(" slots "); out_dec(tb); out_puts(" B\n");
    return 0;
}

static int cmd_uptime(int argc, char **argv)
{
    (void)argc; (void)argv;
    uint32_t t = ticks;
    out_puts("up "); out_dec(t / TICK_HZ); out_putc('.');
    uint32_t frac = (t % TICK_HZ) * 100 / TICK_HZ;
    if (frac < 10) out_putc('0');
    out_dec(frac);
    out_puts(" s ("); out_dec(t); out_puts(" ticks)\n");
    return 0;
}

static int cmd_date(int argc, char **argv)
{
    uint32_t s;
    if (argc > 1) {
        if (!parse_dec(argv[1], &s)) { out_puts("usage: date [SEC]\n"); return 1; }
        rtc_set(s);
    }
    out_dec(rtc_now());
    out_putc('\n');
    return 0;
}

static int cmd_clear(int argc, char **argv)
{
    (void)argc; (void)argv;
    con_clear();
    return 0;
}

static int cmd_font(int argc, char **argv)
{
    if (argc < 2) {
        out_puts(con_mode == CON_MODE_60x21 ? "font: 60x21 (4x6)\n" : "font: 40x16 (6x8)\n");
        return 0;
    }
    if (!strcmp(argv[1], "40")) con_set_mode(CON_MODE_40x16);
    else if (!strcmp(argv[1], "60")) con_set_mode(CON_MODE_60x21);
    else { out_puts("usage: font [40|60]\n"); return 1; }
    return 0;
}

static int cmd_pwd(int argc, char **argv)
{
    (void)argc; (void)argv;
    out_puts(vfs_getcwd());
    out_putc('\n');
    return 0;
}

static int cmd_cd(int argc, char **argv)
{
    const char *target = argc > 1 ? argv[1] : "/home";
    if (vfs_chdir(target) != VFS_OK) {
        out_puts("cd: no such directory\n");
        return 1;
    }
    return 0;
}

static void list_cb(const char *name, uint32_t size, void *ctx)
{
    (void)ctx;
    out_puts(name);
    out_putc(' ');
    out_dec(size);
    out_putc('\n');
}

static int cmd_simple(uint8_t cmd)
{
    uint16_t got;
    int r = v2l_call(cmd, 0, 0, io_buf, V2L_MAX, &got);
    link_status(r);
    if (r >= 0) print_text(io_buf, got);
    if (r >= 0 && (!got || io_buf[got - 1] != '\n')) out_putc('\n');
    return r ? 1 : 0;
}

static int cmd_ls(int argc, char **argv)
{
    char abs[VFS_PATH_MAX];
    const char *path = argc > 1 ? argv[1] : vfs_getcwd();
    if (vfs_resolve(path, abs, sizeof abs) != VFS_OK) { out_puts("ls: invalid path\n"); return 1; }
    if (!strcmp(abs, "/")) { out_puts("bin  dev  home  mnt  tmp\n"); return 0; }
    if (!strcmp(abs, "/mnt")) { out_puts("pi\n"); return 0; }
    if (!strcmp(abs, "/dev")) { out_puts("null  tty\n"); return 0; }
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    if (m == VFS_MNT_BIN) {
        for (int i = 0; i < applet_count; i++) {
            out_puts(applets[i].name);
            out_putc('\n');
        }
        return 0;
    }
    if (m == VFS_MNT_HOME) { ffs_list(list_cb, 0); return 0; }
    if (m == VFS_MNT_TMP)  { ramfs_list(list_cb, 0); return 0; }
    if (m == VFS_MNT_PI)   { return cmd_simple(V2L_LIST); }
    out_puts("ls: no such directory\n");
    return 1;
}

static int cmd_mkfs(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (ffs_format() == FFS_OK) { out_puts("formatted /home\n"); return 0; }
    out_puts("mkfs: error\n");
    return 1;
}

static int cmd_echo(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (i > 1) out_putc(' ');
        out_puts(argv[i]);
    }
    out_putc('\n');
    return 0;
}

static int cat_fd(int fd)
{
    for (;;) {
        int got = vfs_read(fd, io_buf, V2L_MAX);
        if (got < 0) { vfs_status(got); return 1; }
        if (got == 0) break;
        print_text(io_buf, (uint16_t)got);
    }
    return 0;
}

static int cmd_cat(int argc, char **argv)
{
    if (argc < 2) return cat_fd(0);
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char abs[VFS_PATH_MAX];
        if (vfs_resolve(argv[i], abs, sizeof abs) != VFS_OK) { vfs_status(VFS_EINVAL); return 1; }
        const char *rel = 0;
        int m = vfs_mount_of(abs, &rel);
        if (m == VFS_MNT_PI) {
            static uint8_t req[6 + 32];
            size_t nl = strlen(rel);
            if (!nl || nl > 32) { out_puts("cat: name too long\n"); return 1; }
            for (uint32_t off = 0;; ) {
                req[0] = (uint8_t)(off >> 24); req[1] = (uint8_t)(off >> 16);
                req[2] = (uint8_t)(off >> 8);  req[3] = (uint8_t)off;
                req[4] = V2L_MAX >> 8; req[5] = V2L_MAX & 0xFF;
                memcpy(req + 6, rel, nl);
                uint16_t got;
                int r = v2l_call(V2L_READ, req, (uint16_t)(6 + nl), io_buf, V2L_MAX, &got);
                if (r) { link_status(r); if (r > 0) { print_text(io_buf, got); out_putc('\n'); } return 1; }
                print_text(io_buf, got);
                off += got;
                if (got < V2L_MAX) break;
            }
            continue;
        }
        int fd = vfs_open(abs, VFS_O_RDONLY);
        if (fd < 0) { vfs_status(fd); return 1; }
        if (cat_fd(fd)) rc = 1;
        vfs_close(fd);
    }
    return rc;
}

static int open_input(int argc, char **argv, int idx, int *opened)
{
    *opened = 0;
    if (idx >= argc) return 0;
    int fd = vfs_open(argv[idx], VFS_O_RDONLY);
    if (fd < 0) { vfs_status(fd); return -1; }
    *opened = 1;
    return fd;
}

static int cmd_head(int argc, char **argv)
{
    uint32_t n = 10;
    int idx = 1;
    if (idx + 1 < argc && !strcmp(argv[idx], "-n")) {
        if (!parse_dec(argv[idx + 1], &n)) { out_puts("usage: head [-n N] [PATH]\n"); return 1; }
        idx += 2;
    }
    int opened = 0;
    int fd = open_input(argc, argv, idx, &opened);
    if (fd < 0) return 1;
    uint32_t lines = 0;
    while (lines < n) {
        int got = vfs_read(fd, io_buf, 1);
        if (got <= 0) break;
        char c = (char)io_buf[0];
        out_putc(c);
        if (c == '\n') lines++;
    }
    if (opened) vfs_close(fd);
    return 0;
}

static int cmd_tail(int argc, char **argv)
{
    uint32_t n = 10;
    int idx = 1;
    if (idx + 1 < argc && !strcmp(argv[idx], "-n")) {
        if (!parse_dec(argv[idx + 1], &n)) { out_puts("usage: tail [-n N] [PATH]\n"); return 1; }
        idx += 2;
    }
    int opened = 0;
    int fd = open_input(argc, argv, idx, &opened);
    if (fd < 0) return 1;
    /* Buffer input in exec arena (up to 64 KB). */
    char *buf = (char *)(uintptr_t)exec_area_start();
    uint32_t cap = exec_area_end() - exec_area_start();
    if (cap > 65536u) cap = 65536u;
    uint32_t len = 0;
    while (len < cap) {
        int got = vfs_read(fd, buf + len, cap - len);
        if (got <= 0) break;
        len += (uint32_t)got;
    }
    if (opened) vfs_close(fd);
    uint32_t start = len;
    uint32_t count = 0;
    if (len && buf[len - 1] == '\n') start = len - 1;
    while (start > 0) {
        start--;
        if (buf[start] == '\n') {
            if (++count >= n) { start++; break; }
        }
    }
    for (uint32_t i = start; i < len; i++) out_putc(buf[i]);
    return 0;
}

static int str_contains(const char *hay, size_t hlen, const char *needle)
{
    size_t nlen = strlen(needle);
    if (!nlen) return 1;
    if (nlen > hlen) return 0;
    for (size_t i = 0; i + nlen <= hlen; i++) {
        if (memcmp(hay + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int cmd_grep(int argc, char **argv)
{
    if (argc < 2) { out_puts("usage: grep PATTERN [PATH]\n"); return 1; }
    const char *pat = argv[1];
    int opened = 0;
    int fd = open_input(argc, argv, 2, &opened);
    if (fd < 0) return 1;
    char lbuf[128];
    size_t ll = 0;
    int found = 0;
    for (;;) {
        int got = vfs_read(fd, io_buf, 1);
        if (got <= 0) {
            if (ll && str_contains(lbuf, ll, pat)) {
                for (size_t i = 0; i < ll; i++) out_putc(lbuf[i]);
                out_putc('\n');
                found = 1;
            }
            break;
        }
        char c = (char)io_buf[0];
        if (c == '\n') {
            if (str_contains(lbuf, ll, pat)) {
                for (size_t i = 0; i < ll; i++) out_putc(lbuf[i]);
                out_putc('\n');
                found = 1;
            }
            ll = 0;
        } else if (ll < sizeof lbuf - 1) {
            lbuf[ll++] = c;
        }
    }
    if (opened) vfs_close(fd);
    return found ? 0 : 1;
}

static int cmd_wc(int argc, char **argv)
{
    int opened = 0;
    int fd = open_input(argc, argv, 1, &opened);
    if (fd < 0) return 1;
    uint32_t lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    for (;;) {
        int got = vfs_read(fd, io_buf, V2L_MAX);
        if (got <= 0) break;
        for (int i = 0; i < got; i++) {
            char c = (char)io_buf[i];
            bytes++;
            if (c == '\n') lines++;
            if (c == ' ' || c == '\n' || c == '\t' || c == '\r') in_word = 0;
            else if (!in_word) { in_word = 1; words++; }
        }
    }
    if (opened) vfs_close(fd);
    out_dec(lines); out_putc(' '); out_dec(words); out_putc(' '); out_dec(bytes); out_putc('\n');
    return 0;
}

static int cmd_hexdump(int argc, char **argv)
{
    if (argc < 2) { out_puts("usage: hexdump PATH [LEN]\n"); return 1; }
    uint32_t max_len = 256;
    if (argc > 2 && !parse_hex(argv[2], &max_len)) { out_puts("usage: hexdump PATH [LEN]\n"); return 1; }
    int fd = vfs_open(argv[1], VFS_O_RDONLY);
    if (fd < 0) { vfs_status(fd); return 1; }
    uint32_t off = 0;
    while (off < max_len) {
        uint32_t want = max_len - off;
        if (want > 8) want = 8;
        int got = vfs_read(fd, io_buf, want);
        if (got <= 0) break;
        out_hex(off, 4); out_putc(':');
        for (int i = 0; i < 8; i++) {
            out_putc(' ');
            if (i < got) out_hex(io_buf[i], 2);
            else out_puts("  ");
        }
        out_puts("  ");
        for (int i = 0; i < got; i++) {
            char c = (char)io_buf[i];
            out_putc(c >= 0x20 && c < 0x7F ? c : '.');
        }
        out_putc('\n');
        off += (uint32_t)got;
    }
    vfs_close(fd);
    return 0;
}

static int cmd_cp(int argc, char **argv)
{
    if (argc < 3) { out_puts("usage: cp SRC DST\n"); return 1; }
    int sfd = vfs_open(argv[1], VFS_O_RDONLY);
    if (sfd < 0) { vfs_status(sfd); return 1; }
    uint8_t *buf = (uint8_t *)(uintptr_t)exec_area_start();
    uint32_t cap = exec_area_end() - exec_area_start();
    if (cap > 65536u) cap = 65536u;
    uint32_t len = 0;
    for (;;) {
        if (len >= cap) { vfs_close(sfd); vfs_status(VFS_ENOSPC); return 1; }
        int got = vfs_read(sfd, buf + len, cap - len);
        if (got < 0) { vfs_close(sfd); vfs_status(got); return 1; }
        if (got == 0) break;
        len += (uint32_t)got;
    }
    vfs_close(sfd);
    int r = vfs_write_all(argv[2], buf, len);
    if (r) { vfs_status(r); return 1; }
    return 0;
}

static int cmd_mv(int argc, char **argv)
{
    if (argc < 3) { out_puts("usage: mv SRC DST\n"); return 1; }
    if (cmd_cp(argc, argv)) return 1;
    int r = vfs_unlink(argv[1]);
    if (r) { vfs_status(r); return 1; }
    return 0;
}

static int cmd_put(int argc, char **argv)
{
    if (argc < 3) { out_puts("usage: put PATH TEXT\n"); return 1; }
    char buf[128];
    uint32_t n = 0;
    if (shell_put_tail && *shell_put_tail) {
        size_t tl = strlen(shell_put_tail);
        if (tl >= sizeof buf - 1) tl = sizeof buf - 2;
        memcpy(buf, shell_put_tail, tl);
        n = (uint32_t)tl;
    } else {
        for (int i = 2; i < argc; i++) {
            if (i > 2 && n < sizeof buf - 1) buf[n++] = ' ';
            size_t al = strlen(argv[i]);
            for (size_t k = 0; k < al && n < sizeof buf - 1; k++) buf[n++] = argv[i][k];
        }
    }
    buf[n++] = '\n';
    int r = vfs_write_all(argv[1], buf, n);
    if (r) { vfs_status(r); return 1; }
    return 0;
}

static int cmd_save(int argc, char **argv)
{
    uint32_t addr, len;
    if (argc < 4 || !parse_hex(argv[2], &addr) || !parse_hex(argv[3], &len) || len > 0x40000) {
        out_puts("usage: save PATH ADDR LEN (hex)\n");
        return 1;
    }
    uint32_t t0 = ticks;
    int r = vfs_write_all(argv[1], (const void *)(uintptr_t)addr, len);
    if (r) { vfs_status(r); return 1; }
    uint32_t ms = (ticks - t0) * 1000 / TICK_HZ;
    out_puts("saved "); out_dec(len); out_puts(" B in "); out_dec(ms); out_puts(" ms\n");
    return 0;
}

static int cmd_rm(int argc, char **argv)
{
    if (argc < 2) { out_puts("usage: rm PATH\n"); return 1; }
    int r = vfs_unlink(argv[1]);
    if (r) { vfs_status(r); return 1; }
    return 0;
}

static int cmd_run(int argc, char **argv)
{
    if (argc < 2) { out_puts("usage: run PATH [ARG]\n"); return 1; }
    int r = exec_load(argv[1]);
    if (r == EXEC_EFORMAT || r == EXEC_EBIG) { out_puts("run: "); out_puts(exec_error(r)); out_putc('\n'); return 1; }
    if (r) { vfs_status(r); return 1; }
    r = exec_run(argc > 2 ? argv[2] : "");
    if (r == EXEC_EABORT) {
        out_puts("interrupted\n");
        return 130;
    } else if (r) {
        out_puts("exit ");
        if (r < 0) { out_putc('-'); r = -r; }
        out_dec((uint32_t)r); out_putc('\n');
    }
    return r;
}

static int cmd_mem(int argc, char **argv)
{
    uint32_t addr, len = 32;
    if (argc < 2 || !parse_hex(argv[1], &addr) || (argc > 2 && !parse_hex(argv[2], &len))) {
        out_puts("usage: mem ADDR [LEN] (hex)\n");
        return 1;
    }
    if (len > 0x80) len = 0x80;
    for (uint32_t i = 0; i < len; i += 8) {
        out_hex(addr + i, 6); out_putc(':');
        for (uint32_t j = i; j < i + 8 && j < len; j++) {
            out_putc(' ');
            out_hex(*(volatile uint8_t *)(uintptr_t)(addr + j), 2);
        }
        out_putc('\n');
    }
    return 0;
}

static int cmd_poke(int argc, char **argv)
{
    uint32_t addr, val;
    if (argc < 3 || !parse_hex(argv[1], &addr) || !parse_hex(argv[2], &val)) {
        out_puts("usage: poke ADDR BYTE (hex)\n");
        return 1;
    }
    *(volatile uint8_t *)(uintptr_t)addr = (uint8_t)val;
    return 0;
}

static int cmd_off(int argc, char **argv)
{
    (void)argc; (void)argv;
    out_puts("off: press ON to wake\n");
    P_LCD_POWER &= (uint8_t)~0x02;
    on_pressed = 0;
    P_ONKEY = 0;
    P_SLEEP = 0;
    P_LCD_POWER |= 0x02;
    out_puts("awake\n");
    return 0;
}

static int cmd_gray(int argc, char **argv)
{
    (void)argc; (void)argv;
    uint8_t light[3][LCD_STRIDE], dark[3][LCD_STRIDE];
    for (int k = 0; k < 3; k++)
        for (int xb = 0; xb < LCD_STRIDE; xb++) {
            uint8_t l = 0, d = 0;
            for (int bit = 0; bit < 8; bit++) {
                int shade = (xb * 8 + bit) / 60;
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
    out_puts("gray: "); out_dec(gray_frames - f0); out_puts(" frames\n");
    return 0;
}

static int cmd_link(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "wire")) link_set_mode(LINK_WIRE);
    else if (argc > 1 && !strcmp(argv[1], "engine")) link_set_mode(LINK_ENGINE);
    else if (argc > 1) { out_puts("usage: link [wire|engine]\n"); return 1; }
    out_puts(link_mode() == LINK_WIRE ? "link: wire mode ($60000E)\n" : "link: engine mode ($60000F)\n");
    return 0;
}

static int cmd_ping(int argc, char **argv)
{
    static uint8_t req[V2L_MAX];
    uint32_t n = 16;
    if (argc > 1 && (!parse_dec(argv[1], &n) || n > V2L_MAX)) { out_puts("usage: ping [0-1024]\n"); return 1; }
    for (uint32_t i = 0; i < n; i++) req[i] = (uint8_t)(i * 7 + 1);
    uint16_t got;
    uint32_t t0 = ticks;
    int r = v2l_call(V2L_PING, req, (uint16_t)n, io_buf, V2L_MAX, &got);
    uint32_t dt = ticks - t0;
    if (r) { link_status(r); if (r > 0) { print_text(io_buf, got); out_putc('\n'); } return 1; }
    if (got != n || memcmp(req, io_buf, n)) { out_puts("ping: echo differs\n"); return 1; }
    uint32_t ms = dt * 1000 / TICK_HZ;
    out_puts("ping "); out_dec(n); out_puts(" B ok, "); out_dec(ms); out_puts(" ms");
    if (ms) { out_puts(", "); out_dec((n + 6) * 2 * 1000 / ms); out_puts(" B/s"); }
    out_putc('\n');
    return 0;
}

static int cmd_info(int argc, char **argv)
{
    (void)argc; (void)argv;
    return cmd_simple(V2L_INFO);
}

const struct applet applets[] = {
    { "help",    cmd_help },
    { "about",   cmd_about },
    { "uname",   cmd_uname },
    { "free",    cmd_free },
    { "df",      cmd_df },
    { "uptime",  cmd_uptime },
    { "date",    cmd_date },
    { "clear",   cmd_clear },
    { "font",    cmd_font },
    { "pwd",     cmd_pwd },
    { "cd",      cmd_cd },
    { "ls",      cmd_ls },
    { "mkfs",    cmd_mkfs },
    { "echo",    cmd_echo },
    { "cat",     cmd_cat },
    { "head",    cmd_head },
    { "tail",    cmd_tail },
    { "grep",    cmd_grep },
    { "wc",      cmd_wc },
    { "hexdump", cmd_hexdump },
    { "cp",      cmd_cp },
    { "mv",      cmd_mv },
    { "rm",      cmd_rm },
    { "put",     cmd_put },
    { "save",    cmd_save },
    { "run",     cmd_run },
    { "vi",      cmd_vi },
    { "as",      cmd_as },
    { "cc",      cmd_cc },
    { "mem",     cmd_mem },
    { "poke",    cmd_poke },
    { "off",     cmd_off },
    { "gray",    cmd_gray },
    { "link",    cmd_link },
    { "ping",    cmd_ping },
    { "info",    cmd_info },
};

const int applet_count = (int)(sizeof applets / sizeof applets[0]);

const struct applet *applet_find(const char *name)
{
    for (int i = 0; i < applet_count; i++) {
        if (!strcmp(applets[i].name, name)) return &applets[i];
    }
    return 0;
}
