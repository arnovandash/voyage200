#include "vi.h"
#include "console.h"
#include "exec.h"
#include "hw.h"
#include "kbd.h"
#include "lib.h"
#include "vfs.h"

#define VI_GAP_CAP   65536u
#define VI_UNDO_CAP  32768u
#define VI_YANK_CAP  1024u

enum { MODE_NORMAL = 0, MODE_INSERT, MODE_CMD, MODE_SEARCH };

/* All editor buffers live transiently in the exec arena (0 B kernel .bss). */
struct vi_state {
    char    *buf;
    uint32_t cap;
    uint32_t gap_s;
    uint32_t gap_e;

    char    *undo;
    uint32_t undo_len;
    uint32_t undo_pos;
    uint8_t  undo_valid;

    char    *yank;
    uint32_t yank_len;

    uint32_t top_line;
    int      mode;
    int      dirty;
    char     path[VFS_PATH_MAX];
    char     msg[60];
    char     cmd[48];
    int      cmd_len;
    char     search[32];
    int      search_len;
};

static uint32_t text_len(const struct vi_state *v)
{
    return v->gap_s + (v->cap - v->gap_e);
}

static char text_at(const struct vi_state *v, uint32_t i)
{
    return (i < v->gap_s) ? v->buf[i] : v->buf[v->gap_e + (i - v->gap_s)];
}

static void move_gap(struct vi_state *v, uint32_t pos)
{
    uint32_t len = text_len(v);
    if (pos > len) pos = len;
    if (pos < v->gap_s) {
        uint32_t n = v->gap_s - pos;
        memmove(v->buf + v->gap_e - n, v->buf + pos, n);
        v->gap_s -= n;
        v->gap_e -= n;
    } else if (pos > v->gap_s) {
        uint32_t n = pos - v->gap_s;
        memmove(v->buf + v->gap_s, v->buf + v->gap_e, n);
        v->gap_s += n;
        v->gap_e += n;
    }
}

static void save_undo(struct vi_state *v)
{
    uint32_t len = text_len(v);
    if (len > VI_UNDO_CAP) { v->undo_valid = 0; return; }
    uint32_t p1 = v->gap_s;
    uint32_t p2 = v->cap - v->gap_e;
    if (p1) memcpy(v->undo, v->buf, p1);
    if (p2) memcpy(v->undo + p1, v->buf + v->gap_e, p2);
    v->undo_len = len;
    v->undo_pos = v->gap_s;
    v->undo_valid = 1;
}

static void restore_undo(struct vi_state *v)
{
    if (!v->undo_valid) { memcpy(v->msg, "nothing to undo", 16); return; }
    uint32_t len = v->undo_len;
    if (len > v->cap) return;
    v->gap_s = v->undo_pos <= len ? v->undo_pos : len;
    uint32_t after = len - v->gap_s;
    v->gap_e = v->cap - after;
    if (v->gap_s) memcpy(v->buf, v->undo, v->gap_s);
    if (after) memcpy(v->buf + v->gap_e, v->undo + v->gap_s, after);
    v->dirty = 1;
    v->undo_valid = 0;
}

static int insert_char(struct vi_state *v, char c)
{
    if (v->gap_s >= v->gap_e) return 0;
    v->buf[v->gap_s++] = c;
    v->dirty = 1;
    return 1;
}

static void delete_before(struct vi_state *v)
{
    if (v->gap_s > 0) { v->gap_s--; v->dirty = 1; }
}

static void delete_at(struct vi_state *v)
{
    if (v->gap_e < v->cap) { v->gap_e++; v->dirty = 1; }
}

static uint32_t line_start(const struct vi_state *v, uint32_t pos)
{
    while (pos > 0 && text_at(v, pos - 1) != '\n') pos--;
    return pos;
}

static uint32_t line_end(const struct vi_state *v, uint32_t pos)
{
    uint32_t len = text_len(v);
    while (pos < len && text_at(v, pos) != '\n') pos++;
    return pos;
}

static void cursor_lc(const struct vi_state *v, uint32_t *out_line, uint32_t *out_col)
{
    uint32_t l = 0, ls = 0;
    for (uint32_t i = 0; i < v->gap_s; i++) {
        if (v->buf[i] == '\n') { l++; ls = i + 1; }
    }
    *out_line = l;
    *out_col = v->gap_s - ls;
}

static uint32_t offset_of_line(const struct vi_state *v, uint32_t target)
{
    uint32_t len = text_len(v);
    uint32_t l = 0;
    for (uint32_t i = 0; i < len; i++) {
        if (l == target) return i;
        if (text_at(v, i) == '\n') l++;
    }
    return len;
}

static void set_msg(struct vi_state *v, const char *s)
{
    size_t n = strlen(s);
    if (n >= sizeof v->msg) n = sizeof v->msg - 1;
    memcpy(v->msg, s, n);
    v->msg[n] = 0;
}

static int vi_load(struct vi_state *v, const char *path)
{
    char abs[VFS_PATH_MAX];
    if (vfs_resolve(path, abs, sizeof abs) != VFS_OK) { set_msg(v, "invalid path"); return -1; }
    memcpy(v->path, abs, strlen(abs) + 1);
    v->gap_s = 0;
    v->gap_e = v->cap;
    v->top_line = 0;
    v->dirty = 0;
    v->undo_valid = 0;

    int fd = vfs_open(abs, VFS_O_RDONLY);
    if (fd < 0) {
        set_msg(v, "[new file]");
        return 0;
    }
    uint32_t total = 0;
    while (total < v->cap) {
        int got = vfs_read(fd, v->buf + total, v->cap - total);
        if (got <= 0) break;
        total += (uint32_t)got;
    }
    vfs_close(fd);
    /* Place text after gap so cursor starts at byte 0. */
    if (total) {
        memmove(v->buf + v->cap - total, v->buf, total);
        v->gap_e = v->cap - total;
    }
    set_msg(v, "");
    return 0;
}

static int vi_save(struct vi_state *v, const char *path)
{
    if (path && *path) {
        char abs[VFS_PATH_MAX];
        if (vfs_resolve(path, abs, sizeof abs) != VFS_OK) { set_msg(v, "invalid path"); return -1; }
        memcpy(v->path, abs, strlen(abs) + 1);
    }
    if (!v->path[0]) { set_msg(v, "no file name"); return -1; }
    /* Linearize temporarily by moving gap to end. */
    uint32_t old_pos = v->gap_s;
    uint32_t len = text_len(v);
    move_gap(v, len);
    int r = vfs_write_all(v->path, v->buf, len);
    move_gap(v, old_pos);
    if (r) { set_msg(v, "write error"); return -1; }
    v->dirty = 0;
    set_msg(v, "written");
    return 0;
}

static void render(struct vi_state *v)
{
    int text_rows = con_rows - 1;
    uint32_t cl, cc;
    cursor_lc(v, &cl, &cc);
    if (cl < v->top_line) v->top_line = cl;
    if (cl >= v->top_line + (uint32_t)text_rows) v->top_line = cl - (uint32_t)text_rows + 1;

    con_cursor(0);
    uint32_t len = text_len(v);
    uint32_t off = offset_of_line(v, v->top_line);
    int cur_sr = 0, cur_sc = 0;

    for (int r = 0; r < text_rows; r++) {
        con_puts("\x1B[");
        con_dec((uint32_t)(r + 1));
        con_puts(";1H");
        if (off >= len && !(r == 0 && len == 0)) {
            con_putc('~');
            con_puts("\x1B[K");
            continue;
        }
        int col = 0;
        while (off < len) {
            char c = text_at(v, off);
            if (off == v->gap_s) { cur_sr = r; cur_sc = col; }
            off++;
            if (c == '\n') break;
            if (col < con_cols) {
                con_putc((c >= 0x20 && c < 0x7F) ? c : ' ');
                col++;
            }
        }
        if (off == len && v->gap_s == len && (int)cl == (int)v->top_line + r) {
            cur_sr = r; cur_sc = col;
        }
        con_puts("\x1B[K");
    }

    /* Status line (inverted). */
    con_puts("\x1B[");
    con_dec((uint32_t)con_rows);
    con_puts(";1H\x1B[7m");
    int used = 0;
    if (v->mode == MODE_CMD) {
        con_putc(':'); used++;
        for (int i = 0; i < v->cmd_len && used < con_cols; i++, used++) con_putc(v->cmd[i]);
    } else if (v->mode == MODE_SEARCH) {
        con_putc('/'); used++;
        for (int i = 0; i < v->search_len && used < con_cols; i++, used++) con_putc(v->search[i]);
    } else {
        const char *m = (v->mode == MODE_INSERT) ? "INS " : "NOR ";
        con_puts(m); used += 4;
        const char *fn = v->path[0] ? v->path : "[new]";
        for (int i = 0; fn[i] && used < con_cols - 18; i++, used++) con_putc(fn[i]);
        if (v->dirty && used < con_cols - 14) { con_puts("[+]"); used += 3; }
        if (v->msg[0] && used < con_cols - 12) {
            con_putc(' '); used++;
            for (int i = 0; v->msg[i] && used < con_cols - 10; i++, used++) con_putc(v->msg[i]);
        }
        con_putc(' '); used++;
        con_dec(cl + 1); con_putc(':'); con_dec(cc + 1);
        used += 5;
    }
    while (used++ < con_cols) con_putc(' ');
    con_puts("\x1B[0m");

    /* Position cursor. */
    if (v->mode == MODE_CMD) {
        con_puts("\x1B["); con_dec((uint32_t)con_rows); con_putc(';');
        con_dec((uint32_t)(v->cmd_len + 2)); con_putc('H');
    } else if (v->mode == MODE_SEARCH) {
        con_puts("\x1B["); con_dec((uint32_t)con_rows); con_putc(';');
        con_dec((uint32_t)(v->search_len + 2)); con_putc('H');
    } else {
        if (cur_sc >= con_cols) cur_sc = con_cols - 1;
        con_puts("\x1B["); con_dec((uint32_t)(cur_sr + 1)); con_putc(';');
        con_dec((uint32_t)(cur_sc + 1)); con_putc('H');
    }
    con_cursor(1);
}

static void insert_auto_indent(struct vi_state *v)
{
    uint32_t ls = line_start(v, v->gap_s);
    uint32_t spaces = 0;
    while (ls + spaces < v->gap_s && text_at(v, ls + spaces) == ' ') spaces++;
    insert_char(v, '\n');
    while (spaces-- > 0) insert_char(v, ' ');
}

static void do_yank_line(struct vi_state *v)
{
    uint32_t ls = line_start(v, v->gap_s);
    uint32_t le = line_end(v, v->gap_s);
    uint32_t len = text_len(v);
    if (le < len && text_at(v, le) == '\n') le++;
    uint32_t n = le - ls;
    if (n > VI_YANK_CAP) n = VI_YANK_CAP;
    for (uint32_t i = 0; i < n; i++) v->yank[i] = text_at(v, ls + i);
    v->yank_len = n;
}

static void do_delete_line(struct vi_state *v)
{
    save_undo(v);
    do_yank_line(v);
    uint32_t ls = line_start(v, v->gap_s);
    uint32_t le = line_end(v, v->gap_s);
    uint32_t len = text_len(v);
    if (le < len && text_at(v, le) == '\n') le++;
    move_gap(v, ls);
    v->gap_e += (le - ls);
    v->dirty = 1;
}

static void do_search_next(struct vi_state *v)
{
    if (v->search_len <= 0) return;
    uint32_t len = text_len(v);
    uint32_t sl = (uint32_t)v->search_len;
    for (uint32_t step = 1; step <= len; step++) {
        uint32_t pos = (v->gap_s + step) % (len ? len : 1);
        if (pos + sl > len) continue;
        int match = 1;
        for (uint32_t k = 0; k < sl; k++) {
            if (text_at(v, pos + k) != v->search[k]) { match = 0; break; }
        }
        if (match) { move_gap(v, pos); set_msg(v, ""); return; }
    }
    set_msg(v, "not found");
}

static int is_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

int cmd_vi(int argc, char **argv)
{
    static struct vi_state v;
    memset(&v, 0, sizeof v);
    uint8_t *arena = (uint8_t *)(uintptr_t)exec_area_start();
    if (exec_area_end() - exec_area_start() < VI_GAP_CAP + VI_UNDO_CAP + VI_YANK_CAP) {
        con_puts("vi: not enough RAM\n");
        return 1;
    }
    v.buf  = (char *)arena;
    v.cap  = VI_GAP_CAP;
    v.undo = (char *)(arena + VI_GAP_CAP);
    v.yank = (char *)(arena + VI_GAP_CAP + VI_UNDO_CAP);
    v.gap_e = v.cap;

    if (argc > 1) vi_load(&v, argv[1]);
    else { set_msg(&v, "[new]"); }

    con_clear();
    int pending = 0;
    for (;;) {
        render(&v);
        int k;
        while ((k = kbd_get()) < 0) cpu_idle();

        if (v.mode == MODE_INSERT) {
            if (k == K_ESC || k == 0x03) {
                if (v.gap_s > 0 && text_at(&v, v.gap_s - 1) != '\n') move_gap(&v, v.gap_s - 1);
                v.mode = MODE_NORMAL;
            } else if (k == K_ENTER) {
                insert_auto_indent(&v);
            } else if (k == K_BACKSPACE) {
                delete_before(&v);
            } else if (k == '\t') {
                insert_char(&v, ' '); insert_char(&v, ' ');
            } else if (k >= 0x20 && k < 0x7F) {
                insert_char(&v, (char)k);
            }
            continue;
        }

        if (v.mode == MODE_CMD) {
            if (k == K_ESC || k == 0x03) {
                v.mode = MODE_NORMAL;
            } else if (k == K_BACKSPACE) {
                if (v.cmd_len > 0) v.cmd_len--;
                else v.mode = MODE_NORMAL;
            } else if (k == K_ENTER) {
                v.cmd[v.cmd_len] = 0;
                v.mode = MODE_NORMAL;
                char *c = v.cmd;
                if (!strcmp(c, "q")) {
                    if (v.dirty) set_msg(&v, "unsaved! (:q!)");
                    else break;
                } else if (!strcmp(c, "q!")) {
                    break;
                } else if (!strcmp(c, "w")) {
                    vi_save(&v, 0);
                } else if (c[0] == 'w' && c[1] == ' ') {
                    vi_save(&v, c + 2);
                } else if (!strcmp(c, "wq") || !strcmp(c, "x")) {
                    if (vi_save(&v, 0) == 0) break;
                } else if (c[0] == 'e' && c[1] == ' ') {
                    vi_load(&v, c + 2);
                } else {
                    uint32_t ln;
                    if (parse_dec(c, &ln) && ln > 0) move_gap(&v, offset_of_line(&v, ln - 1));
                    else set_msg(&v, "unknown cmd");
                }
            } else if (k >= 0x20 && k < 0x7F && v.cmd_len < (int)sizeof v.cmd - 1) {
                v.cmd[v.cmd_len++] = (char)k;
            }
            continue;
        }

        if (v.mode == MODE_SEARCH) {
            if (k == K_ESC || k == 0x03) {
                v.mode = MODE_NORMAL;
            } else if (k == K_BACKSPACE) {
                if (v.search_len > 0) v.search_len--;
                else v.mode = MODE_NORMAL;
            } else if (k == K_ENTER) {
                v.search[v.search_len] = 0;
                v.mode = MODE_NORMAL;
                do_search_next(&v);
            } else if (k >= 0x20 && k < 0x7F && v.search_len < (int)sizeof v.search - 1) {
                v.search[v.search_len++] = (char)k;
            }
            continue;
        }

        /* MODE_NORMAL */
        if (pending == 'd') {
            pending = 0;
            if (k == 'd') do_delete_line(&v);
            continue;
        }
        if (pending == 'y') {
            pending = 0;
            if (k == 'y') { do_yank_line(&v); set_msg(&v, "yanked"); }
            continue;
        }
        if (pending == 'g') {
            pending = 0;
            if (k == 'g') move_gap(&v, 0);
            continue;
        }
        if (pending == 'r') {
            pending = 0;
            if (k >= 0x20 && k < 0x7F && v.gap_e < v.cap) {
                save_undo(&v);
                v.buf[v.gap_e] = (char)k;
                v.dirty = 1;
            }
            continue;
        }

        set_msg(&v, "");
        uint32_t len = text_len(&v);
        if (k == 'h' || k == K_LEFT) {
            if (v.gap_s > 0) move_gap(&v, v.gap_s - 1);
        } else if (k == 'l' || k == K_RIGHT) {
            if (v.gap_s < len) move_gap(&v, v.gap_s + 1);
        } else if (k == 'j' || k == K_DOWN) {
            uint32_t cl, cc; cursor_lc(&v, &cl, &cc);
            uint32_t nls = offset_of_line(&v, cl + 1);
            if (nls < len) {
                uint32_t nle = line_end(&v, nls);
                uint32_t target = nls + cc;
                move_gap(&v, target <= nle ? target : nle);
            }
        } else if (k == 'k' || k == K_UP) {
            uint32_t cl, cc; cursor_lc(&v, &cl, &cc);
            if (cl > 0) {
                uint32_t pls = offset_of_line(&v, cl - 1);
                uint32_t ple = line_end(&v, pls);
                uint32_t target = pls + cc;
                move_gap(&v, target <= ple ? target : ple);
            }
        } else if (k == '0') {
            move_gap(&v, line_start(&v, v.gap_s));
        } else if (k == '$') {
            move_gap(&v, line_end(&v, v.gap_s));
        } else if (k == 'w') {
            uint32_t p = v.gap_s;
            while (p < len && is_word(text_at(&v, p))) p++;
            while (p < len && !is_word(text_at(&v, p))) p++;
            move_gap(&v, p);
        } else if (k == 'b') {
            uint32_t p = v.gap_s;
            if (p > 0) p--;
            while (p > 0 && !is_word(text_at(&v, p))) p--;
            while (p > 0 && is_word(text_at(&v, p - 1))) p--;
            move_gap(&v, p);
        } else if (k == 'G') {
            move_gap(&v, len);
        } else if (k == 0x06) {                           /* Ctrl-F: page down */
            uint32_t cl, cc; cursor_lc(&v, &cl, &cc);
            move_gap(&v, offset_of_line(&v, cl + (uint32_t)(con_rows - 2)));
        } else if (k == 0x02) {                           /* Ctrl-B: page up */
            uint32_t cl, cc; cursor_lc(&v, &cl, &cc);
            uint32_t nl = cl > (uint32_t)(con_rows - 2) ? cl - (uint32_t)(con_rows - 2) : 0;
            move_gap(&v, offset_of_line(&v, nl));
        } else if (k == 'i') {
            save_undo(&v); v.mode = MODE_INSERT;
        } else if (k == 'a') {
            save_undo(&v);
            if (v.gap_s < len) move_gap(&v, v.gap_s + 1);
            v.mode = MODE_INSERT;
        } else if (k == 'o') {
            save_undo(&v);
            move_gap(&v, line_end(&v, v.gap_s));
            insert_auto_indent(&v);
            v.mode = MODE_INSERT;
        } else if (k == 'O') {
            save_undo(&v);
            move_gap(&v, line_start(&v, v.gap_s));
            insert_char(&v, '\n');
            move_gap(&v, v.gap_s - 1);
            v.mode = MODE_INSERT;
        } else if (k == 'x') {
            save_undo(&v); delete_at(&v);
        } else if (k == 'p') {
            if (v.yank_len) {
                save_undo(&v);
                uint32_t le = line_end(&v, v.gap_s);
                if (le < len && text_at(&v, le) == '\n') le++;
                move_gap(&v, le);
                for (uint32_t i = 0; i < v.yank_len; i++) insert_char(&v, v.yank[i]);
            }
        } else if (k == 'u') {
            restore_undo(&v);
        } else if (k == 'd' || k == 'y' || k == 'g' || k == 'r') {
            pending = k;
        } else if (k == ':') {
            v.cmd_len = 0; v.mode = MODE_CMD;
        } else if (k == '/') {
            v.search_len = 0; v.mode = MODE_SEARCH;
        } else if (k == 'n') {
            do_search_next(&v);
        }
    }

    con_clear();
    return 0;
}
