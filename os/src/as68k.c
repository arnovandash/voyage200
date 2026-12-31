#include "as68k.h"
#include "applets.h"
#include "exec.h"
#include "lib.h"
#include "vfs.h"

#define MAX_SYMS 512
#define MAX_RELS 1024
#define MAX_CODE 32768u

struct sym {
    char     name[24];
    uint32_t val;
    uint8_t  defined;
    uint8_t  is_equ;
};

struct as_ctx {
    struct sym *syms;
    int         nsym;
    uint32_t   *rels;
    int         nrel;
    uint8_t    *code;
    uint32_t    pc;
    uint32_t    max_code;
    int         pass;
    int         line;
    char       *err;
    size_t      err_max;
    int         failed;
};

static void as_err(struct as_ctx *c, const char *msg)
{
    if (c->failed) return;
    c->failed = 1;
    if (!c->err || !c->err_max) return;
    size_t p = 0;
    const char *pre = "line ";
    while (*pre && p < c->err_max - 1) c->err[p++] = *pre++;
    char num[12]; int nn = 0;
    uint32_t v = (uint32_t)c->line;
    do { num[nn++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (nn && p < c->err_max - 1) c->err[p++] = num[--nn];
    if (p < c->err_max - 2) { c->err[p++] = ':'; c->err[p++] = ' '; }
    while (*msg && p < c->err_max - 1) c->err[p++] = *msg++;
    c->err[p] = 0;
}

static void put8(struct as_ctx *c, uint8_t b)
{
    if (c->pass == 2) {
        if (c->pc >= c->max_code) { as_err(c, "output too big"); return; }
        c->code[c->pc] = b;
    }
    c->pc++;
}

static void put16(struct as_ctx *c, uint16_t w)
{
    put8(c, (uint8_t)(w >> 8));
    put8(c, (uint8_t)(w & 0xFF));
}

static void put32(struct as_ctx *c, uint32_t v)
{
    put16(c, (uint16_t)(v >> 16));
    put16(c, (uint16_t)(v & 0xFFFF));
}

static void add_rel(struct as_ctx *c, uint32_t off)
{
    if (c->pass != 2) return;
    if (c->nrel >= MAX_RELS) { as_err(c, "too many relocs"); return; }
    c->rels[c->nrel++] = off;
}

static void align2(struct as_ctx *c)
{
    if (c->pc & 1) put8(c, 0);
}

static char to_lower(char ch) { return (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch; }
static int is_sp(char ch) { return ch == ' ' || ch == '\t' || ch == '\r'; }
static int is_id0(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '.'; }
static int is_id(char ch) { return is_id0(ch) || (ch >= '0' && ch <= '9'); }

static int strieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (to_lower(*a) != to_lower(*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static struct sym *sym_find(struct as_ctx *c, const char *name)
{
    for (int i = 0; i < c->nsym; i++) {
        if (!strcmp(c->syms[i].name, name)) return &c->syms[i];
    }
    return 0;
}

static void sym_set(struct as_ctx *c, const char *name, uint32_t val, int is_equ)
{
    struct sym *s = sym_find(c, name);
    if (!s) {
        if (c->nsym >= MAX_SYMS) { as_err(c, "too many symbols"); return; }
        s = &c->syms[c->nsym++];
        size_t n = strlen(name);
        if (n > 23) n = 23;
        memcpy(s->name, name, n);
        s->name[n] = 0;
    } else if (c->pass == 1 && s->defined && !is_equ) {
        as_err(c, "duplicate label");
        return;
    }
    s->val = val;
    s->defined = 1;
    s->is_equ = (uint8_t)is_equ;
}

static const char *skip_ws(const char *p) { while (is_sp(*p)) p++; return p; }

/* Parse register name; returns 0..7 for d0-d7, 8..15 for a0-a7/sp/fp, -1 otherwise. */
static int parse_reg(const char **pp)
{
    const char *p = skip_ws(*pp);
    char c0 = to_lower(p[0]);
    if (c0 == 's' && to_lower(p[1]) == 'p' && !is_id(p[2])) { *pp = p + 2; return 15; }
    if (c0 == 'f' && to_lower(p[1]) == 'p' && !is_id(p[2])) { *pp = p + 2; return 14; }
    if ((c0 == 'd' || c0 == 'a') && p[1] >= '0' && p[1] <= '7' && !is_id(p[2])) {
        *pp = p + 2;
        return (c0 == 'd' ? 0 : 8) + (p[1] - '0');
    }
    return -1;
}

static int parse_int_or_sym(struct as_ctx *c, const char **pp, int32_t *out, int *is_reloc)
{
    const char *p = skip_ws(*pp);
    int neg = 0;
    *is_reloc = 0;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') p++;
    p = skip_ws(p);

    int32_t val = 0;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        if (!*p) return 0;
        while ((*p >= '0' && *p <= '9') || (to_lower(*p) >= 'a' && to_lower(*p) <= 'f')) {
            char d = to_lower(*p++);
            val = (val << 4) | (d <= '9' ? d - '0' : d - 'a' + 10);
        }
    } else if (*p == '$') {
        p++;
        while ((*p >= '0' && *p <= '9') || (to_lower(*p) >= 'a' && to_lower(*p) <= 'f')) {
            char d = to_lower(*p++);
            val = (val << 4) | (d <= '9' ? d - '0' : d - 'a' + 10);
        }
    } else if (*p >= '0' && *p <= '9') {
        while (*p >= '0' && *p <= '9') val = val * 10 + (*p++ - '0');
    } else if (is_id0(*p)) {
        char name[24]; int n = 0;
        while (is_id(*p) && n < 23) name[n++] = *p++;
        name[n] = 0;
        struct sym *s = sym_find(c, name);
        if (s && s->defined) {
            val = (int32_t)s->val;
            if (!s->is_equ) *is_reloc = 1;
        } else if (c->pass == 2) {
            as_err(c, "undefined symbol");
            return 0;
        } else {
            val = 0;
            *is_reloc = 1;
        }
    } else {
        return 0;
    }

    *out = neg ? -val : val;
    *pp = p;
    return 1;
}

/* Effective address representation. */
struct ea {
    uint8_t  mode;      /* 0..7 */
    uint8_t  reg;       /* 0..7 */
    uint8_t  ext_kind;  /* 0=none, 1=word, 2=long, 3=imm */
    int32_t  val;
    int      reloc;
};

static int parse_ea(struct as_ctx *c, const char **pp, struct ea *ea, int sz)
{
    memset(ea, 0, sizeof *ea);
    const char *p = skip_ws(*pp);

    /* #imm */
    if (*p == '#') {
        p++;
        int rel = 0; int32_t v = 0;
        if (!parse_int_or_sym(c, &p, &v, &rel)) { as_err(c, "bad immediate"); return 0; }
        ea->mode = 7; ea->reg = 4; ea->ext_kind = (sz == 2) ? 2 : 1; ea->val = v; ea->reloc = rel;
        *pp = p;
        return 1;
    }

    /* -(aN) */
    if (p[0] == '-' && p[1] == '(') {
        const char *q = p + 2;
        int r = parse_reg(&q);
        q = skip_ws(q);
        if (r >= 8 && *q == ')') {
            ea->mode = 4; ea->reg = (uint8_t)(r - 8);
            *pp = q + 1;
            return 1;
        }
    }

    /* (aN) or (aN)+ */
    if (*p == '(') {
        const char *q = p + 1;
        int r = parse_reg(&q);
        q = skip_ws(q);
        if (r >= 8 && *q == ')') {
            q++;
            if (*q == '+') { ea->mode = 3; q++; }
            else ea->mode = 2;
            ea->reg = (uint8_t)(r - 8);
            *pp = q;
            return 1;
        }
    }

    /* dN or aN */
    {
        const char *q = p;
        int r = parse_reg(&q);
        if (r >= 0) {
            q = skip_ws(q);
            if (*q == 0 || *q == ',' || *q == '|' || *q == ';') {
                ea->mode = (uint8_t)(r < 8 ? 0 : 1);
                ea->reg  = (uint8_t)(r & 7);
                *pp = q;
                return 1;
            }
        }
    }

    /* disp(aN) or abs.l label/addr */
    int rel = 0; int32_t v = 0;
    if (!parse_int_or_sym(c, &p, &v, &rel)) { as_err(c, "bad operand"); return 0; }
    p = skip_ws(p);
    if (*p == '(') {
        p++;
        int r = parse_reg(&p);
        p = skip_ws(p);
        if (r < 8 || *p != ')') { as_err(c, "bad (aN)"); return 0; }
        ea->mode = 5; ea->reg = (uint8_t)(r - 8); ea->ext_kind = 1; ea->val = v;
        *pp = p + 1;
        return 1;
    }

    /* Absolute long (always relocatable if it's a label). */
    ea->mode = 7; ea->reg = 1; ea->ext_kind = 2; ea->val = v; ea->reloc = rel;
    *pp = p;
    return 1;
}

static uint16_t ea_bits(const struct ea *ea)
{
    return (uint16_t)(((ea->mode & 7) << 3) | (ea->reg & 7));
}

static void emit_ea_ext(struct as_ctx *c, const struct ea *ea)
{
    if (ea->ext_kind == 1) {
        put16(c, (uint16_t)(ea->val & 0xFFFF));
    } else if (ea->ext_kind == 2) {
        if (ea->reloc) add_rel(c, c->pc);
        put32(c, (uint32_t)ea->val);
    }
}

static int parse_size_suffix(char *mnem, int *sz)
{
    /* Returns 0=.b, 1=.w, 2=.l (default 2=.l for our C compiler, 1=.w for word ops). */
    char *dot = 0;
    for (char *q = mnem; *q; q++) if (*q == '.') { dot = q; break; }
    if (!dot) { *sz = -1; return 0; }
    *dot = 0;
    char s = to_lower(dot[1]);
    if (s == 'b') *sz = 0;
    else if (s == 'w') *sz = 1;
    else if (s == 'l') *sz = 2;
    else return -1;
    return 0;
}

static int cond_code(const char *s)
{
    if (strieq(s, "eq")) return 7;
    if (strieq(s, "ne")) return 6;
    if (strieq(s, "lt")) return 13;
    if (strieq(s, "le")) return 15;
    if (strieq(s, "gt")) return 14;
    if (strieq(s, "ge")) return 12;
    if (strieq(s, "lo") || strieq(s, "cs")) return 5;
    if (strieq(s, "ls")) return 3;
    if (strieq(s, "hi")) return 2;
    if (strieq(s, "hs") || strieq(s, "cc")) return 4;
    if (strieq(s, "ra")) return 0;
    if (strieq(s, "sr")) return 1;
    return -1;
}

static int expect_comma(struct as_ctx *c, const char **pp)
{
    const char *p = skip_ws(*pp);
    if (*p != ',') { as_err(c, "expected ','"); return 0; }
    *pp = skip_ws(p + 1);
    return 1;
}

static void assemble_line(struct as_ctx *c, const char *line)
{
    const char *p = skip_ws(line);
    if (!*p || *p == '|' || *p == ';') return;

    /* Labels: may have multiple or be followed by instruction on same line. */
    while (is_id0(*p)) {
        const char *q = p;
        while (is_id(*q)) q++;
        if (*q == ':') {
            char lname[24];
            size_t n = (size_t)(q - p);
            if (n > 23) n = 23;
            memcpy(lname, p, n); lname[n] = 0;
            sym_set(c, lname, c->pc, 0);
            p = skip_ws(q + 1);
            if (!*p || *p == '|' || *p == ';') return;
        } else {
            break;
        }
    }

    char mnem[24]; int mn = 0;
    while (*p && !is_sp(*p) && *p != '|' && *p != ';' && mn < 23) mnem[mn++] = *p++;
    mnem[mn] = 0;
    p = skip_ws(p);

    /* Directives */
    if (mnem[0] == '.') {
        if (strieq(mnem, ".text") || strieq(mnem, ".data")) return;
        if (strieq(mnem, ".even") || strieq(mnem, ".align")) { align2(c); return; }
        if (strieq(mnem, ".equ")) {
            char name[24]; int n = 0;
            while (is_id(*p) && n < 23) name[n++] = *p++;
            name[n] = 0;
            if (!expect_comma(c, &p)) return;
            int rel = 0; int32_t v = 0;
            if (!parse_int_or_sym(c, &p, &v, &rel)) { as_err(c, "bad .equ"); return; }
            sym_set(c, name, (uint32_t)v, 1);
            return;
        }
        if (strieq(mnem, ".space")) {
            int rel = 0; int32_t v = 0;
            if (!parse_int_or_sym(c, &p, &v, &rel) || v < 0) { as_err(c, "bad .space"); return; }
            for (int32_t i = 0; i < v; i++) put8(c, 0);
            return;
        }
        if (strieq(mnem, ".byte") || strieq(mnem, ".word") || strieq(mnem, ".long")) {
            int kind = to_lower(mnem[1]);
            for (;;) {
                int rel = 0; int32_t v = 0;
                if (!parse_int_or_sym(c, &p, &v, &rel)) { as_err(c, "bad data"); return; }
                if (kind == 'b') put8(c, (uint8_t)v);
                else if (kind == 'w') put16(c, (uint16_t)v);
                else { if (rel) add_rel(c, c->pc); put32(c, (uint32_t)v); }
                p = skip_ws(p);
                if (*p == ',') { p++; continue; }
                break;
            }
            return;
        }
        if (strieq(mnem, ".ascii") || strieq(mnem, ".asciz")) {
            if (*p != '"') { as_err(c, "expected string"); return; }
            p++;
            while (*p && *p != '"') {
                if (*p == '\\') {
                    p++;
                    if (*p == 'n') put8(c, '\n');
                    else if (*p == 'r') put8(c, '\r');
                    else if (*p == 't') put8(c, '\t');
                    else if (*p == '0') put8(c, 0);
                    else put8(c, (uint8_t)*p);
                    if (*p) p++;
                } else {
                    put8(c, (uint8_t)*p++);
                }
            }
            if (strieq(mnem, ".asciz")) put8(c, 0);
            return;
        }
        as_err(c, "unknown directive");
        return;
    }

    int sz = -1;
    if (parse_size_suffix(mnem, &sz) < 0) { as_err(c, "bad size suffix"); return; }
    int dsz = (sz < 0) ? 1 : sz;   /* default .w */
    align2(c);

    if (strieq(mnem, "nop"))  { put16(c, 0x4E71); return; }
    if (strieq(mnem, "rts"))  { put16(c, 0x4E75); return; }
    if (strieq(mnem, "unlk")) {
        int r = parse_reg(&p);
        if (r < 8) { as_err(c, "expected aN"); return; }
        put16(c, (uint16_t)(0x4E58 | (r & 7)));
        return;
    }
    if (strieq(mnem, "link")) {
        int r = parse_reg(&p);
        if (r < 8 || !expect_comma(c, &p)) { as_err(c, "bad link"); return; }
        if (*p == '#') p++;
        int rel = 0; int32_t v = 0;
        if (!parse_int_or_sym(c, &p, &v, &rel)) { as_err(c, "bad link disp"); return; }
        put16(c, (uint16_t)(0x4E50 | (r & 7)));
        put16(c, (uint16_t)(v & 0xFFFF));
        return;
    }
    if (strieq(mnem, "swap")) {
        int r = parse_reg(&p);
        if (r < 0 || r >= 8) { as_err(c, "expected dN"); return; }
        put16(c, (uint16_t)(0x4840 | r));
        return;
    }
    if (strieq(mnem, "ext")) {
        int r = parse_reg(&p);
        if (r < 0 || r >= 8) { as_err(c, "expected dN"); return; }
        put16(c, (uint16_t)((dsz == 2 ? 0x48C0 : 0x4880) | r));
        return;
    }
    if (strieq(mnem, "trap")) {
        if (*p == '#') p++;
        int rel = 0; int32_t v = 0;
        if (!parse_int_or_sym(c, &p, &v, &rel)) { as_err(c, "bad trap"); return; }
        put16(c, (uint16_t)(0x4E40 | (v & 15)));
        return;
    }

    /* Branches: bXX label (16-bit PC-relative). */
    if ((to_lower(mnem[0]) == 'b') && strlen(mnem) == 3) {
        int cc = cond_code(mnem + 1);
        if (cc >= 0) {
            int rel = 0; int32_t target = 0;
            if (!parse_int_or_sym(c, &p, &target, &rel)) { as_err(c, "bad branch"); return; }
            int32_t disp = target - (int32_t)(c->pc + 2);
            put16(c, (uint16_t)(0x6000 | (cc << 8)));
            put16(c, (uint16_t)(disp & 0xFFFF));
            return;
        }
    }

    /* Set on condition: sXX dN */
    if ((to_lower(mnem[0]) == 's') && strlen(mnem) == 3) {
        int cc = cond_code(mnem + 1);
        if (cc >= 0 && cc >= 2) {
            int r = parse_reg(&p);
            if (r < 0 || r >= 8) { as_err(c, "expected dN"); return; }
            put16(c, (uint16_t)(0x50C0 | (cc << 8) | r));
            return;
        }
    }

    /* jmp / jsr / pea */
    if (strieq(mnem, "jmp") || strieq(mnem, "jsr") || strieq(mnem, "pea")) {
        struct ea src;
        if (!parse_ea(c, &p, &src, 2)) return;
        uint16_t op = strieq(mnem, "jmp") ? 0x4EC0 : strieq(mnem, "jsr") ? 0x4E80 : 0x4840;
        put16(c, (uint16_t)(op | ea_bits(&src)));
        emit_ea_ext(c, &src);
        return;
    }

    /* Single-operand ALU: clr/neg/not/tst */
    if (strieq(mnem, "clr") || strieq(mnem, "neg") || strieq(mnem, "not") || strieq(mnem, "tst")) {
        struct ea dst;
        if (!parse_ea(c, &p, &dst, dsz)) return;
        uint16_t op = strieq(mnem, "clr") ? 0x4200 : strieq(mnem, "neg") ? 0x4400 :
                      strieq(mnem, "not") ? 0x4600 : 0x4A00;
        put16(c, (uint16_t)(op | (dsz << 6) | ea_bits(&dst)));
        emit_ea_ext(c, &dst);
        return;
    }

    /* moveq #imm, dN */
    if (strieq(mnem, "moveq")) {
        if (*p == '#') p++;
        int rel = 0; int32_t v = 0;
        if (!parse_int_or_sym(c, &p, &v, &rel) || !expect_comma(c, &p)) return;
        int r = parse_reg(&p);
        if (r < 0 || r >= 8) { as_err(c, "expected dN"); return; }
        put16(c, (uint16_t)(0x7000 | (r << 9) | (v & 0xFF)));
        return;
    }

    /* lea src, aN */
    if (strieq(mnem, "lea")) {
        struct ea src;
        if (!parse_ea(c, &p, &src, 2) || !expect_comma(c, &p)) return;
        int r = parse_reg(&p);
        if (r < 8) { as_err(c, "expected aN"); return; }
        put16(c, (uint16_t)(0x41C0 | ((r & 7) << 9) | ea_bits(&src)));
        emit_ea_ext(c, &src);
        return;
    }

    /* move / movea */
    if (strieq(mnem, "move") || strieq(mnem, "movea")) {
        struct ea src, dst;
        if (!parse_ea(c, &p, &src, dsz) || !expect_comma(c, &p)) return;
        if (!parse_ea(c, &p, &dst, dsz)) return;
        static const uint16_t msz[3] = { 0x1000, 0x3000, 0x2000 };
        uint16_t op = (uint16_t)(msz[dsz] | (dst.reg << 9) | (dst.mode << 6) | ea_bits(&src));
        put16(c, op);
        emit_ea_ext(c, &src);
        emit_ea_ext(c, &dst);
        return;
    }

    /* addq / subq */
    if (strieq(mnem, "addq") || strieq(mnem, "subq")) {
        if (*p == '#') p++;
        int rel = 0; int32_t v = 0;
        if (!parse_int_or_sym(c, &p, &v, &rel) || !expect_comma(c, &p)) return;
        struct ea dst;
        if (!parse_ea(c, &p, &dst, dsz)) return;
        uint16_t op = strieq(mnem, "addq") ? 0x5000 : 0x5100;
        put16(c, (uint16_t)(op | ((v & 7) << 9) | (dsz << 6) | ea_bits(&dst)));
        emit_ea_ext(c, &dst);
        return;
    }

    /* addi/subi/andi/ori/cmpi #imm, dst */
    if (strieq(mnem, "addi") || strieq(mnem, "subi") || strieq(mnem, "andi") ||
        strieq(mnem, "ori")  || strieq(mnem, "cmpi")) {
        struct ea imm, dst;
        if (!parse_ea(c, &p, &imm, dsz) || imm.mode != 7 || imm.reg != 4 || !expect_comma(c, &p)) return;
        if (!parse_ea(c, &p, &dst, dsz)) return;
        uint16_t op = strieq(mnem, "ori")  ? 0x0000 : strieq(mnem, "andi") ? 0x0200 :
                      strieq(mnem, "subi") ? 0x0400 : strieq(mnem, "addi") ? 0x0600 : 0x0C00;
        put16(c, (uint16_t)(op | (dsz << 6) | ea_bits(&dst)));
        emit_ea_ext(c, &imm);
        emit_ea_ext(c, &dst);
        return;
    }

    /* muls / mulu / divs / divu src, dN */
    if (strieq(mnem, "muls") || strieq(mnem, "mulu") || strieq(mnem, "divs") || strieq(mnem, "divu")) {
        struct ea src;
        if (!parse_ea(c, &p, &src, 1) || !expect_comma(c, &p)) return;
        int r = parse_reg(&p);
        if (r < 0 || r >= 8) { as_err(c, "expected dN"); return; }
        uint16_t op = strieq(mnem, "mulu") ? 0xC0C0 : strieq(mnem, "muls") ? 0xC1C0 :
                      strieq(mnem, "divu") ? 0x80C0 : 0x81C0;
        put16(c, (uint16_t)(op | (r << 9) | ea_bits(&src)));
        emit_ea_ext(c, &src);
        return;
    }

    /* Shifts: lsl/lsr/asl/asr (#n|dM), dN */
    if (strieq(mnem, "lsl") || strieq(mnem, "lsr") || strieq(mnem, "asl") || strieq(mnem, "asr")) {
        int left = to_lower(mnem[2]) == 'l';
        int logical = to_lower(mnem[0]) == 'l';
        uint16_t count_bits = 0, ir = 0;
        if (*p == '#') {
            p++;
            int rel = 0; int32_t v = 0;
            if (!parse_int_or_sym(c, &p, &v, &rel)) return;
            count_bits = (uint16_t)(v & 7);
            ir = 0;
        } else {
            int r = parse_reg(&p);
            if (r < 0 || r >= 8) { as_err(c, "bad shift count"); return; }
            count_bits = (uint16_t)r;
            ir = 1;
        }
        if (!expect_comma(c, &p)) return;
        int d = parse_reg(&p);
        if (d < 0 || d >= 8) { as_err(c, "expected dN"); return; }
        uint16_t op = (uint16_t)(0xE000 | (count_bits << 9) | (left << 8) | (dsz << 6) | (ir << 5) | (logical ? 8 : 0) | d);
        put16(c, op);
        return;
    }

    /* adda / suba / cmpa src, aN */
    if (strieq(mnem, "adda") || strieq(mnem, "suba") || strieq(mnem, "cmpa")) {
        struct ea src;
        if (!parse_ea(c, &p, &src, dsz) || !expect_comma(c, &p)) return;
        int r = parse_reg(&p);
        if (r < 8) { as_err(c, "expected aN"); return; }
        uint16_t base = strieq(mnem, "adda") ? 0xD0C0 : strieq(mnem, "suba") ? 0x90C0 : 0xB0C0;
        if (dsz == 2) base |= 0x0100;
        put16(c, (uint16_t)(base | ((r & 7) << 9) | ea_bits(&src)));
        emit_ea_ext(c, &src);
        return;
    }

    /* add / sub / and / or / eor / cmp */
    if (strieq(mnem, "add") || strieq(mnem, "sub") || strieq(mnem, "and") ||
        strieq(mnem, "or")  || strieq(mnem, "eor") || strieq(mnem, "cmp")) {
        struct ea src, dst;
        if (!parse_ea(c, &p, &src, dsz) || !expect_comma(c, &p)) return;
        if (!parse_ea(c, &p, &dst, dsz)) return;
        uint16_t op = strieq(mnem, "add") ? 0xD000 : strieq(mnem, "sub") ? 0x9000 :
                      strieq(mnem, "and") ? 0xC000 : strieq(mnem, "or")  ? 0x8000 :
                      strieq(mnem, "eor") ? 0xB100 : 0xB000;
        if (strieq(mnem, "eor")) {
            if (src.mode != 0) { as_err(c, "eor src must be dN"); return; }
            put16(c, (uint16_t)(op | (src.reg << 9) | (dsz << 6) | ea_bits(&dst)));
            emit_ea_ext(c, &dst);
        } else if (dst.mode == 0) {
            put16(c, (uint16_t)(op | (dst.reg << 9) | (dsz << 6) | ea_bits(&src)));
            emit_ea_ext(c, &src);
        } else if (dst.mode == 1 && (strieq(mnem, "add") || strieq(mnem, "sub") || strieq(mnem, "cmp"))) {
            uint16_t base = strieq(mnem, "add") ? 0xD0C0 : strieq(mnem, "sub") ? 0x90C0 : 0xB0C0;
            if (dsz == 2) base |= 0x0100;
            put16(c, (uint16_t)(base | (dst.reg << 9) | ea_bits(&src)));
            emit_ea_ext(c, &src);
        } else if (src.mode == 0 && !strieq(mnem, "cmp")) {
            put16(c, (uint16_t)(op | (src.reg << 9) | 0x0100 | (dsz << 6) | ea_bits(&dst)));
            emit_ea_ext(c, &dst);
        } else {
            as_err(c, "bad operand combo");
        }
        return;
    }

    as_err(c, "unknown instruction");
}

static void be32_put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

int as68k_assemble_buf(const char *src, uint32_t src_len,
                       uint8_t *out_v2x, uint32_t out_max, uint32_t *out_len,
                       char *err, size_t err_max)
{
    if (out_max < 64) return -1;
    /* Place symbol and reloc tables right after the output buffer in caller arena,
     * or safely in the tail of the exec area. */
    uint8_t *tab = (uint8_t *)(uintptr_t)exec_area_start() + 131072u;
    struct as_ctx c;
    memset(&c, 0, sizeof c);
    c.syms = (struct sym *)tab;
    c.rels = (uint32_t *)(tab + MAX_SYMS * sizeof(struct sym));
    c.code = out_v2x + 20;
    c.max_code = out_max - 20;
    if (c.max_code > MAX_CODE) c.max_code = MAX_CODE;
    c.err = err;
    c.err_max = err_max;
    if (err && err_max) err[0] = 0;

    char lbuf[160];
    for (int pass = 1; pass <= 2; pass++) {
        c.pass = pass;
        c.pc = 0;
        c.line = 1;
        uint32_t i = 0;
        while (i < src_len && !c.failed) {
            size_t n = 0;
            while (i < src_len && src[i] != '\n') {
                if (n < sizeof lbuf - 1) lbuf[n++] = src[i];
                i++;
            }
            lbuf[n] = 0;
            if (i < src_len && src[i] == '\n') i++;
            assemble_line(&c, lbuf);
            c.line++;
        }
        if (c.failed) return -1;
    }

    align2(&c);
    uint32_t img_sz = c.pc;
    uint32_t total = 20 + img_sz + (uint32_t)c.nrel * 4;
    if (total > out_max) { as_err(&c, "v2x exceeds buffer"); return -1; }

    memcpy(out_v2x, "V2X\1", 4);
    be32_put(out_v2x + 4, img_sz);
    be32_put(out_v2x + 8, 0);          /* bss */
    be32_put(out_v2x + 12, 0);         /* entry offset */
    be32_put(out_v2x + 16, (uint32_t)c.nrel);
    for (int k = 0; k < c.nrel; k++) {
        be32_put(out_v2x + 20 + img_sz + (uint32_t)k * 4, c.rels[k]);
    }
    if (out_len) *out_len = total;
    return 0;
}

int cmd_as(int argc, char **argv)
{
    if (argc < 2) { out_puts("usage: as SRC [-o OUT.V2X]\n"); return 1; }
    const char *src_path = argv[1];
    const char *out_path = "/home/a.v2x";
    if (argc >= 4 && !strcmp(argv[2], "-o")) out_path = argv[3];

    uint8_t *arena = (uint8_t *)(uintptr_t)exec_area_start();
    char *src = (char *)arena;
    uint8_t *v2x = arena + 98304u;

    int fd = vfs_open(src_path, VFS_O_RDONLY);
    if (fd < 0) { vfs_status(fd); return 1; }
    uint32_t slen = 0;
    while (slen < 32768u) {
        int got = vfs_read(fd, src + slen, 32768u - slen);
        if (got <= 0) break;
        slen += (uint32_t)got;
    }
    vfs_close(fd);

    char err[80];
    uint32_t out_len = 0;
    if (as68k_assemble_buf(src, slen, v2x, 32768u, &out_len, err, sizeof err) != 0) {
        out_puts("as: "); out_puts(err); out_putc('\n');
        return 1;
    }
    int r = vfs_write_all(out_path, v2x, out_len);
    if (r) { vfs_status(r); return 1; }
    out_puts("ok "); out_dec(out_len); out_puts(" B -> "); out_puts(out_path); out_putc('\n');
    return 0;
}
