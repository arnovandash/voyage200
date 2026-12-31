#include "shell.h"
#include "applets.h"
#include "console.h"
#include "exec.h"
#include "flashfs.h"
#include "hw.h"
#include "kbd.h"
#include "lib.h"
#include "ramfs.h"
#include "vfs.h"

#define HIST_MAX  8
#define LINE_MAX  64
#define MAX_STAGE 4
#define MAX_ARGS  12

static char hist[HIST_MAX][LINE_MAX];
static int hist_count;
static int hist_pos;              /* index in 0..hist_count (hist_count = new line) */

static char line[LINE_MAX];
static int line_len;
static int line_cur;

static void redraw_line(void)
{
    con_cursor(0);
    con_putc('\r');
    con_puts("> ");
    for (int i = 0; i < line_len; i++) con_putc(line[i]);
    con_puts("\x1B[K");
    /* Move cursor back from end to line_cur */
    for (int i = line_cur; i < line_len; i++) con_puts("\x1B[D");
    con_cursor(1);
}

static void hist_add(const char *s)
{
    if (!*s) return;
    if (hist_count > 0 && !strcmp(hist[(hist_count - 1) % HIST_MAX], s)) return;
    size_t n = strlen(s);
    if (n >= LINE_MAX) n = LINE_MAX - 1;
    memcpy(hist[hist_count % HIST_MAX], s, n);
    hist[hist_count % HIST_MAX][n] = 0;
    hist_count++;
}

static int run_single(char *stage)
{
    char *argv[MAX_ARGS];
    int argc = 0;
    const char *in_path = 0, *out_path = 0;
    int out_append = 0;
    char *raw_put_tail = 0;

    char *p = stage;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        if (*p == '<') {
            p++;
            while (*p == ' ' || *p == '\t') p++;
            in_path = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = 0;
            continue;
        }
        if (*p == '>') {
            p++;
            out_append = 0;
            if (*p == '>') { out_append = 1; p++; }
            while (*p == ' ' || *p == '\t') p++;
            out_path = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = 0;
            continue;
        }

        if (argc == 2 && !strcmp(argv[0], "put")) {
            raw_put_tail = p;
        }
        if (argc < MAX_ARGS) argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '<' && *p != '>') p++;
        if (*p == '<' || *p == '>') {
            char sep = *p;
            *p = 0;
            /* step back so next iteration sees '<' or '>' */
            /* we handle it by duplicating? Simpler: write a small inline scan below */
            if (sep == '<') {
                p++;
                while (*p == ' ' || *p == '\t') p++;
                in_path = p;
                while (*p && *p != ' ' && *p != '\t') p++;
                if (*p) *p++ = 0;
            } else {
                p++;
                out_append = 0;
                if (*p == '>') { out_append = 1; p++; }
                while (*p == ' ' || *p == '\t') p++;
                out_path = p;
                while (*p && *p != ' ' && *p != '\t') p++;
                if (*p) *p++ = 0;
            }
        } else if (*p) {
            *p++ = 0;
        }
    }

    if (!argc) return 0;

    /* Preserve exact spaces for `put PATH TEXT` when there are no redirections. */
    if (!strcmp(argv[0], "put") && raw_put_tail && !in_path && !out_path) {
        /* Restore null terminators we inserted inside raw_put_tail? We didn't if it's rebuilt below. */
        shell_put_tail = 0;
    } else {
        shell_put_tail = 0;
    }

    int in_fd = -1, out_fd = -1;
    if (in_path) {
        in_fd = vfs_open(in_path, VFS_O_RDONLY);
        if (in_fd < 0) { vfs_status(in_fd); return 1; }
        vfs_set_stdio(0, in_fd);
    }
    if (out_path) {
        int flags = VFS_O_WRONLY | VFS_O_CREAT | (out_append ? VFS_O_APPEND : VFS_O_TRUNC);
        out_fd = vfs_open(out_path, flags);
        if (out_fd < 0) { vfs_status(out_fd); vfs_reset_stdio(); return 1; }
        vfs_set_stdio(1, out_fd);
    }

    int rc = 0;
    const struct applet *a = applet_find(argv[0]);
    if (a) {
        rc = a->fn(argc, argv);
    } else {
        /* Try direct V2X execution: ./prog, /path/prog, /home/<name>.v2x, /home/<name> */
        char cand[VFS_PATH_MAX];
        const char *try_path = 0;
        int r = VFS_ENOENT;
        if (argv[0][0] == '/' || (argv[0][0] == '.' && argv[0][1] == '/')) {
            try_path = argv[0];
            r = exec_load(try_path);
        } else {
            size_t nl = strlen(argv[0]);
            if (nl + 11 < sizeof cand) {
                memcpy(cand, "/home/", 6);
                memcpy(cand + 6, argv[0], nl);
                memcpy(cand + 6 + nl, ".v2x", 5);
                r = exec_load(cand);
                if (r == VFS_ENOENT) {
                    cand[6 + nl] = 0;
                    r = exec_load(cand);
                }
            }
        }
        if (r == 0) {
            rc = exec_run(argc > 1 ? argv[1] : "");
            if (rc == EXEC_EABORT) { out_puts("interrupted\n"); rc = 130; }
            else if (rc) {
                out_puts("exit ");
                if (rc < 0) { out_putc('-'); rc = -rc; }
                out_dec((uint32_t)rc); out_putc('\n');
            }
        } else if (r == EXEC_EFORMAT || r == EXEC_EBIG) {
            out_puts(argv[0]); out_puts(": "); out_puts(exec_error(r)); out_putc('\n');
            rc = 1;
        } else {
            out_puts(argv[0]); out_puts(": unknown (try help)\n");
            rc = 1;
        }
    }

    vfs_reset_stdio();
    return rc;
}

void shell_exec_line(char *s)
{
    /* Fast path for `put PATH TEXT` with no pipe/redir so multiple spaces survive. */
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    /* Check if line starts with "put " and has no '|' '>' '<'. */
    int has_meta = 0;
    for (char *q = p; *q; q++) {
        if (*q == '|' || *q == '>' || *q == '<') { has_meta = 1; break; }
    }
    if (!has_meta && p[0] == 'p' && p[1] == 'u' && p[2] == 't' && p[3] == ' ') {
        char *a1 = p + 4;
        while (*a1 == ' ') a1++;
        char *sp = a1;
        while (*sp && *sp != ' ') sp++;
        if (*sp == ' ') {
            *sp = 0;
            char *txt = sp + 1;
            while (*txt == ' ') txt++;
            char *argv[3] = { "put", a1, txt };
            shell_put_tail = txt;
            const struct applet *a = applet_find("put");
            if (a) a->fn(3, argv);
            shell_put_tail = 0;
            return;
        }
    }

    /* Split pipeline stages on '|'. */
    char *stages[MAX_STAGE];
    int nstage = 0;
    stages[nstage++] = s;
    for (char *q = s; *q && nstage < MAX_STAGE; q++) {
        if (*q == '|') {
            *q = 0;
            stages[nstage++] = q + 1;
        }
    }

    if (nstage == 1) {
        run_single(stages[0]);
        return;
    }

    const char *pfiles[2] = { "/tmp/_p0", "/tmp/_p1" };
    for (int i = 0; i < nstage; i++) {
        if (i > 0) {
            int rfd = vfs_open(pfiles[(i - 1) & 1], VFS_O_RDONLY);
            if (rfd < 0) { vfs_status(rfd); break; }
            vfs_set_stdio(0, rfd);
        }
        if (i + 1 < nstage) {
            int wfd = vfs_open(pfiles[i & 1], VFS_O_WRONLY | VFS_O_CREAT | VFS_O_TRUNC);
            if (wfd < 0) { vfs_status(wfd); vfs_reset_stdio(); break; }
            vfs_set_stdio(1, wfd);
        }
        run_single(stages[i]);
        vfs_reset_stdio();
    }
    vfs_unlink(pfiles[0]);
    vfs_unlink(pfiles[1]);
}

/* Tab completion context. */
struct comp_ctx {
    const char *prefix;
    size_t plen;
    const char *match;
    int count;
    char buf[32];
};

static void comp_cb(const char *name, uint32_t size, void *vctx)
{
    (void)size;
    struct comp_ctx *ctx = (struct comp_ctx *)vctx;
    if (strlen(name) >= ctx->plen && !memcmp(name, ctx->prefix, ctx->plen)) {
        if (ctx->count == 0) {
            size_t nl = strlen(name);
            if (nl > 31) nl = 31;
            memcpy(ctx->buf, name, nl);
            ctx->buf[nl] = 0;
            ctx->match = ctx->buf;
        }
        ctx->count++;
    }
}

static void tab_complete(void)
{
    /* Find start of current token. */
    int tok = line_cur;
    while (tok > 0 && line[tok - 1] != ' ') tok--;
    char pref[32];
    size_t plen = (size_t)(line_cur - tok);
    if (plen == 0 || plen >= sizeof pref) return;
    memcpy(pref, line + tok, plen);
    pref[plen] = 0;

    struct comp_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.prefix = pref;
    ctx.plen = plen;

    if (tok == 0) {
        for (int i = 0; i < applet_count; i++) {
            comp_cb(applets[i].name, 0, &ctx);
        }
    } else {
        const char *cwd = vfs_getcwd();
        if (!strcmp(cwd, "/home")) ffs_list(comp_cb, &ctx);
        else if (!strcmp(cwd, "/tmp")) ramfs_list(comp_cb, &ctx);
    }

    if (ctx.count == 1 && ctx.match) {
        const char *rest = ctx.match + plen;
        size_t rlen = strlen(rest);
        if (line_len + (int)rlen < LINE_MAX - 1) {
            memmove(line + line_cur + rlen, line + line_cur, (size_t)(line_len - line_cur));
            memcpy(line + line_cur, rest, rlen);
            line_len += (int)rlen;
            line_cur += (int)rlen;
            line[line_len] = 0;
            redraw_line();
        }
    }
}

static void prompt(void)
{
    con_puts("> ");
    line_len = 0;
    line_cur = 0;
    line[0] = 0;
    hist_pos = hist_count;
}

void shell_loop(void)
{
    prompt();
    con_cursor(1);

    for (;;) {
        int k = kbd_get();
        if (k < 0) { cpu_idle(); continue; }

        if (k == 0x03) {                                /* Ctrl-C */
            kbd_break = 0;
            con_puts("^C\n");
            prompt();
        } else if (k == 0x01) {                         /* Ctrl-A: home */
            line_cur = 0;
            redraw_line();
        } else if (k == 0x05) {                         /* Ctrl-E: end */
            line_cur = line_len;
            redraw_line();
        } else if (k == '\t') {                         /* Tab completion */
            tab_complete();
        } else if (k == K_LEFT) {
            if (line_cur > 0) { line_cur--; con_puts("\x1B[D"); }
        } else if (k == K_RIGHT) {
            if (line_cur < line_len) { line_cur++; con_puts("\x1B[C"); }
        } else if (k == K_UP) {
            if (hist_count > 0 && hist_pos > 0 && hist_pos > hist_count - HIST_MAX) {
                hist_pos--;
                const char *h = hist[hist_pos % HIST_MAX];
                size_t hl = strlen(h);
                if (hl >= LINE_MAX) hl = LINE_MAX - 1;
                memcpy(line, h, hl);
                line[hl] = 0;
                line_len = line_cur = (int)hl;
                redraw_line();
            }
        } else if (k == K_DOWN) {
            if (hist_pos < hist_count) {
                hist_pos++;
                if (hist_pos == hist_count) {
                    line[0] = 0; line_len = line_cur = 0;
                } else {
                    const char *h = hist[hist_pos % HIST_MAX];
                    size_t hl = strlen(h);
                    if (hl >= LINE_MAX) hl = LINE_MAX - 1;
                    memcpy(line, h, hl);
                    line[hl] = 0;
                    line_len = line_cur = (int)hl;
                }
                redraw_line();
            }
        } else if (k == K_ENTER) {
            con_putc('\n');
            line[line_len] = 0;
            hist_add(line);
            shell_exec_line(line);
            prompt();
        } else if (k == K_BACKSPACE) {
            if (line_cur > 0) {
                memmove(line + line_cur - 1, line + line_cur, (size_t)(line_len - line_cur));
                line_cur--;
                line_len--;
                line[line_len] = 0;
                redraw_line();
            }
        } else if (k == K_CLEAR) {
            line_len = line_cur = 0;
            line[0] = 0;
            redraw_line();
        } else if (k >= 0x20 && k < 0x7F && line_len < con_cols - 3 && line_len < LINE_MAX - 1) {
            if (line_cur == line_len) {
                line[line_len++] = (char)k;
                line_cur++;
                line[line_len] = 0;
                con_putc((char)k);
            } else {
                memmove(line + line_cur + 1, line + line_cur, (size_t)(line_len - line_cur));
                line[line_cur++] = (char)k;
                line_len++;
                line[line_len] = 0;
                redraw_line();
            }
        }
    }
}
