#include "cc.h"
#include "applets.h"
#include "as68k.h"
#include "exec.h"
#include "lib.h"
#include "vfs.h"

#define CC_SRC_CAP   32768u
#define CC_ASM_CAP   65536u
#define CC_V2X_CAP   32768u
#define CC_STR_CAP    4096u

#define MAX_GLOBALS  128
#define MAX_LOCALS    64
#define MAX_MACROS    64
#define MAX_STRINGS  128
#define MAX_LOOPS     16

struct cc_var {
    char    name[24];
    int32_t offset;     /* local: negative from a6, positive arg from a6 */
    uint8_t is_arr;
    uint8_t is_char;
    uint8_t is_ptr;
    int32_t arr_len;
};

struct cc_macro {
    char name[24];
    char val[32];
};

struct cc_str {
    int  id;
    char text[64];
};

enum {
    TOK_EOF = 0, TOK_NUM, TOK_STR, TOK_ID,
    TOK_INT, TOK_CHAR, TOK_SHORT, TOK_VOID, TOK_UNSIGNED,
    TOK_IF, TOK_ELSE, TOK_WHILE, TOK_FOR, TOK_RETURN, TOK_BREAK, TOK_CONTINUE,
    TOK_SIZEOF, TOK_ASM,
    TOK_EQ, TOK_NE, TOK_LE, TOK_GE, TOK_AND, TOK_OR, TOK_SHL, TOK_SHR,
    TOK_INC, TOK_DEC, TOK_PLUSEQ, TOK_MINUSEQ,
};

struct cc_ctx {
    const char *src;
    const char *p;
    int         line;
    int         tok;
    int32_t     tnum;
    char        tstr[64];

    char       *out;
    uint32_t    olen;
    uint32_t    ocap;

    struct cc_var   *globals;
    int              nglobal;
    struct cc_var   *locals;
    int              nlocal;
    int32_t          local_bytes;
    struct cc_macro *macros;
    int              nmacro;
    struct cc_str   *strs;
    int              nstr;

    int              lbl_seq;
    int              loop_brk[MAX_LOOPS];
    int              loop_cnt[MAX_LOOPS];
    int              loop_depth;

    char             err[80];
    int              failed;
};

static void cc_err(struct cc_ctx *c, const char *msg)
{
    if (c->failed) return;
    c->failed = 1;
    size_t p = 0;
    const char *pre = "line ";
    while (*pre && p < sizeof c->err - 1) c->err[p++] = *pre++;
    char num[12]; int nn = 0;
    uint32_t v = (uint32_t)c->line;
    do { num[nn++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (nn && p < sizeof c->err - 1) c->err[p++] = num[--nn];
    if (p < sizeof c->err - 2) { c->err[p++] = ':'; c->err[p++] = ' '; }
    while (*msg && p < sizeof c->err - 1) c->err[p++] = *msg++;
    c->err[p] = 0;
}

static void emit(struct cc_ctx *c, const char *s)
{
    while (*s) {
        if (c->olen >= c->ocap - 1) { cc_err(c, "asm buffer full"); return; }
        c->out[c->olen++] = *s++;
    }
    c->out[c->olen] = 0;
}

static void emit_num(struct cc_ctx *c, int32_t v)
{
    if (v < 0) { emit(c, "-"); v = -v; }
    char b[12]; int n = 0;
    uint32_t u = (uint32_t)v;
    do { b[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (n) {
        char ch[2] = { b[--n], 0 };
        emit(c, ch);
    }
}

static void emit_lbl(struct cc_ctx *c, int id)
{
    emit(c, "_L");
    emit_num(c, id);
}

static int new_lbl(struct cc_ctx *c) { return ++c->lbl_seq; }

static int is_id0(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; }
static int is_id(char ch) { return is_id0(ch) || (ch >= '0' && ch <= '9'); }

static const char *find_macro(struct cc_ctx *c, const char *name)
{
    for (int i = 0; i < c->nmacro; i++) {
        if (!strcmp(c->macros[i].name, name)) return c->macros[i].val;
    }
    return 0;
}

static void next_tok(struct cc_ctx *c)
{
    if (c->failed) { c->tok = TOK_EOF; return; }
    for (;;) {
        while (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n') {
            if (*c->p == '\n') c->line++;
            c->p++;
        }
        /* Comments */
        if (c->p[0] == '/' && c->p[1] == '/') {
            while (*c->p && *c->p != '\n') c->p++;
            continue;
        }
        if (c->p[0] == '/' && c->p[1] == '*') {
            c->p += 2;
            while (*c->p && !(c->p[0] == '*' && c->p[1] == '/')) {
                if (*c->p == '\n') c->line++;
                c->p++;
            }
            if (*c->p) c->p += 2;
            continue;
        }
        /* Simple preprocessor: #define NAME VAL (skip others like #include) */
        if (*c->p == '#') {
            c->p++;
            while (*c->p == ' ' || *c->p == '\t') c->p++;
            char dir[16]; int dn = 0;
            while (is_id(*c->p) && dn < 15) dir[dn++] = *c->p++;
            dir[dn] = 0;
            if (!strcmp(dir, "define") && c->nmacro < MAX_MACROS) {
                while (*c->p == ' ' || *c->p == '\t') c->p++;
                struct cc_macro *m = &c->macros[c->nmacro];
                int nn = 0;
                while (is_id(*c->p) && nn < 23) m->name[nn++] = *c->p++;
                m->name[nn] = 0;
                while (*c->p == ' ' || *c->p == '\t') c->p++;
                int vn = 0;
                while (*c->p && *c->p != '\n' && *c->p != '\r' && vn < 31) m->val[vn++] = *c->p++;
                m->val[vn] = 0;
                if (nn) c->nmacro++;
            }
            while (*c->p && *c->p != '\n') c->p++;
            continue;
        }
        break;
    }

    if (!*c->p) { c->tok = TOK_EOF; return; }

    /* Number */
    if (*c->p >= '0' && *c->p <= '9') {
        int32_t v = 0;
        if (c->p[0] == '0' && (c->p[1] == 'x' || c->p[1] == 'X')) {
            c->p += 2;
            while ((*c->p >= '0' && *c->p <= '9') ||
                   (*c->p >= 'a' && *c->p <= 'f') ||
                   (*c->p >= 'A' && *c->p <= 'F')) {
                char d = *c->p++;
                if (d >= '0' && d <= '9') v = (v << 4) | (d - '0');
                else if (d >= 'a' && d <= 'f') v = (v << 4) | (d - 'a' + 10);
                else v = (v << 4) | (d - 'A' + 10);
            }
        } else {
            while (*c->p >= '0' && *c->p <= '9') v = v * 10 + (*c->p++ - '0');
        }
        c->tnum = v;
        c->tok = TOK_NUM;
        return;
    }

    /* Char literal */
    if (*c->p == '\'') {
        c->p++;
        int ch = *c->p++;
        if (ch == '\\') {
            char e = *c->p++;
            if (e == 'n') ch = '\n';
            else if (e == 'r') ch = '\r';
            else if (e == 't') ch = '\t';
            else if (e == '0') ch = 0;
            else ch = e;
        }
        if (*c->p == '\'') c->p++;
        c->tnum = ch;
        c->tok = TOK_NUM;
        return;
    }

    /* String literal */
    if (*c->p == '"') {
        c->p++;
        int n = 0;
        while (*c->p && *c->p != '"') {
            char ch = *c->p++;
            if (ch == '\\' && *c->p) {
                char e = *c->p++;
                if (e == 'n') ch = '\n';
                else if (e == 'r') ch = '\r';
                else if (e == 't') ch = '\t';
                else if (e == '0') ch = 0;
                else ch = e;
            }
            if (n < 63) c->tstr[n++] = ch;
        }
        c->tstr[n] = 0;
        if (*c->p == '"') c->p++;
        c->tok = TOK_STR;
        return;
    }

    /* Identifier / keyword */
    if (is_id0(*c->p)) {
        int n = 0;
        while (is_id(*c->p) && n < 63) c->tstr[n++] = *c->p++;
        c->tstr[n] = 0;
        const char *mv = find_macro(c, c->tstr);
        if (mv) {
            int32_t v = 0;
            if (parse_dec(mv, (uint32_t *)&v) || parse_hex(mv, (uint32_t *)&v)) {
                c->tnum = v;
                c->tok = TOK_NUM;
                return;
            }
        }
        if (!strcmp(c->tstr, "int")) c->tok = TOK_INT;
        else if (!strcmp(c->tstr, "char")) c->tok = TOK_CHAR;
        else if (!strcmp(c->tstr, "short")) c->tok = TOK_SHORT;
        else if (!strcmp(c->tstr, "void")) c->tok = TOK_VOID;
        else if (!strcmp(c->tstr, "unsigned")) c->tok = TOK_UNSIGNED;
        else if (!strcmp(c->tstr, "if")) c->tok = TOK_IF;
        else if (!strcmp(c->tstr, "else")) c->tok = TOK_ELSE;
        else if (!strcmp(c->tstr, "while")) c->tok = TOK_WHILE;
        else if (!strcmp(c->tstr, "for")) c->tok = TOK_FOR;
        else if (!strcmp(c->tstr, "return")) c->tok = TOK_RETURN;
        else if (!strcmp(c->tstr, "break")) c->tok = TOK_BREAK;
        else if (!strcmp(c->tstr, "continue")) c->tok = TOK_CONTINUE;
        else if (!strcmp(c->tstr, "sizeof")) c->tok = TOK_SIZEOF;
        else if (!strcmp(c->tstr, "asm")) c->tok = TOK_ASM;
        else c->tok = TOK_ID;
        return;
    }

    /* 2-char operators */
    char a = c->p[0], b = c->p[1];
    if (a == '=' && b == '=') { c->p += 2; c->tok = TOK_EQ; return; }
    if (a == '!' && b == '=') { c->p += 2; c->tok = TOK_NE; return; }
    if (a == '<' && b == '=') { c->p += 2; c->tok = TOK_LE; return; }
    if (a == '>' && b == '=') { c->p += 2; c->tok = TOK_GE; return; }
    if (a == '&' && b == '&') { c->p += 2; c->tok = TOK_AND; return; }
    if (a == '|' && b == '|') { c->p += 2; c->tok = TOK_OR; return; }
    if (a == '<' && b == '<') { c->p += 2; c->tok = TOK_SHL; return; }
    if (a == '>' && b == '>') { c->p += 2; c->tok = TOK_SHR; return; }
    if (a == '+' && b == '+') { c->p += 2; c->tok = TOK_INC; return; }
    if (a == '-' && b == '-') { c->p += 2; c->tok = TOK_DEC; return; }
    if (a == '+' && b == '=') { c->p += 2; c->tok = TOK_PLUSEQ; return; }
    if (a == '-' && b == '=') { c->p += 2; c->tok = TOK_MINUSEQ; return; }

    c->tok = (unsigned char)*c->p++;
}

static int expect(struct cc_ctx *c, int tok, const char *msg)
{
    if (c->tok != tok) { cc_err(c, msg); return 0; }
    next_tok(c);
    return 1;
}

static int is_type_tok(int t)
{
    return t == TOK_INT || t == TOK_CHAR || t == TOK_SHORT || t == TOK_VOID || t == TOK_UNSIGNED;
}

static struct cc_var *find_local(struct cc_ctx *c, const char *name)
{
    for (int i = c->nlocal - 1; i >= 0; i--)
        if (!strcmp(c->locals[i].name, name)) return &c->locals[i];
    return 0;
}

static struct cc_var *find_global(struct cc_ctx *c, const char *name)
{
    for (int i = 0; i < c->nglobal; i++)
        if (!strcmp(c->globals[i].name, name)) return &c->globals[i];
    return 0;
}

static int add_str(struct cc_ctx *c, const char *s)
{
    if (c->nstr >= MAX_STRINGS) { cc_err(c, "too many strings"); return 0; }
    struct cc_str *st = &c->strs[c->nstr++];
    st->id = new_lbl(c);
    size_t n = strlen(s);
    if (n > 63) n = 63;
    memcpy(st->text, s, n);
    st->text[n] = 0;
    return st->id;
}

/* Forward declarations */
static void parse_expr(struct cc_ctx *c);
static void parse_stmt(struct cc_ctx *c);

/* Emit code leaving address of variable in a0 (and returns is_char/is_ptr). */
static int emit_var_addr(struct cc_ctx *c, const char *name)
{
    struct cc_var *v = find_local(c, name);
    if (v) {
        emit(c, "  lea "); emit_num(c, v->offset); emit(c, "(a6),a0\n");
        return v->is_char && !v->is_ptr;
    }
    v = find_global(c, name);
    if (v) {
        emit(c, "  lea _g_"); emit(c, v->name); emit(c, ",a0\n");
        return v->is_char && !v->is_ptr;
    }
    cc_err(c, "undefined variable");
    return 0;
}

static void emit_load_a0(struct cc_ctx *c, int is_char)
{
    if (is_char) emit(c, "  move.b (a0),d0\n  ext.w d0\n  ext.l d0\n");
    else         emit(c, "  move.l (a0),d0\n");
}

static void emit_store_a0(struct cc_ctx *c, int is_char)
{
    if (is_char) emit(c, "  move.b d0,(a0)\n");
    else         emit(c, "  move.l d0,(a0)\n");
}

static int parse_lvalue_addr(struct cc_ctx *c, const char *name)
{
    struct cc_var *v = find_local(c, name);
    if (!v) v = find_global(c, name);
    if (!v) { cc_err(c, "undefined variable"); return 0; }
    int is_ch = v->is_char && !v->is_ptr;
    if (c->tok == '[') {
        next_tok(c);
        if (v->is_arr) {
            emit_var_addr(c, name);
        } else {
            emit_var_addr(c, name);
            emit(c, "  move.l (a0),a0\n");
        }
        emit(c, "  move.l a0,-(sp)\n");
        parse_expr(c);
        expect(c, ']', "expected ']'");
        if (!v->is_char) emit(c, "  lsl.l #2,d0\n");
        emit(c, "  move.l (sp)+,a0\n  add.l d0,a0\n");
        return v->is_char;
    }
    (void)is_ch;
    return emit_var_addr(c, name);
}

static void parse_primary(struct cc_ctx *c)
{
    if (c->tok == TOK_NUM) {
        int32_t v = c->tnum;
        next_tok(c);
        if (v >= -128 && v <= 127) { emit(c, "  moveq #"); emit_num(c, v); emit(c, ",d0\n"); }
        else                       { emit(c, "  move.l #"); emit_num(c, v); emit(c, ",d0\n"); }
        return;
    }
    if (c->tok == TOK_STR) {
        int id = add_str(c, c->tstr);
        next_tok(c);
        emit(c, "  lea "); emit_lbl(c, id); emit(c, ",a0\n  move.l a0,d0\n");
        return;
    }
    if (c->tok == '(') {
        next_tok(c);
        parse_expr(c);
        expect(c, ')', "expected ')'");
        return;
    }
    if (c->tok == TOK_SIZEOF) {
        next_tok(c);
        expect(c, '(', "expected '('");
        int sz = 4;
        if (c->tok == TOK_CHAR) { sz = 1; next_tok(c); }
        else if (c->tok == TOK_SHORT) { sz = 2; next_tok(c); }
        else { if (is_type_tok(c->tok)) next_tok(c); else next_tok(c); }
        if (c->tok == '*') { sz = 4; next_tok(c); }
        expect(c, ')', "expected ')'");
        emit(c, "  moveq #"); emit_num(c, sz); emit(c, ",d0\n");
        return;
    }
    if (c->tok == TOK_ID) {
        char name[24];
        size_t nl = strlen(c->tstr);
        if (nl > 23) nl = 23;
        memcpy(name, c->tstr, nl); name[nl] = 0;
        next_tok(c);

        /* Function call */
        if (c->tok == '(') {
            next_tok(c);
            int argc = 0;
            /* Collect up to 6 arg exprs by evaluating right-to-left via simple stack reversal. */
            if (c->tok != ')') {
                const char *arg_starts[6];
                int arg_lines[6];
                int depth = 0;
                /* Push left-to-right into a small temp? Wait: simpler, emit args left-to-right
                 * using fixed order? No, our cdecl callee reads arg0 at 8(a6), arg1 at 12(a6).
                 * Reverse args on stack right-to-left by saving parser state! */
                while (c->tok != ')' && !c->failed) {
                    if (argc >= 6) { cc_err(c, "too many args"); break; }
                    arg_starts[argc] = c->p;
                    arg_lines[argc] = c->line;
                    (void)arg_starts; (void)arg_lines;
                    parse_expr(c);
                    emit(c, "  move.l d0,-(sp)\n");
                    argc++;
                    if (c->tok == ',') next_tok(c);
                    else break;
                    (void)depth;
                }
                /* If argc > 1, reverse pushed longs in place on the stack so arg0 is at (sp)! */
                if (argc == 2) {
                    emit(c, "  move.l (sp),d0\n  move.l 4(sp),(sp)\n  move.l d0,4(sp)\n");
                } else if (argc == 3) {
                    emit(c, "  move.l (sp),d0\n  move.l 8(sp),(sp)\n  move.l d0,8(sp)\n");
                }
            }
            expect(c, ')', "expected ')'");
            emit(c, "  jsr _f_"); emit(c, name); emit(c, "\n");
            if (argc) {
                emit(c, "  add.l #"); emit_num(c, argc * 4); emit(c, ",sp\n");
            }
            return;
        }

        /* Assignment / compound assignment / array / var read */
        if (c->tok == '[') {
            int is_ch = parse_lvalue_addr(c, name);
            if (c->tok == '=') {
                next_tok(c);
                emit(c, "  move.l a0,-(sp)\n");
                parse_expr(c);
                emit(c, "  move.l (sp)+,a0\n");
                emit_store_a0(c, is_ch);
            } else {
                emit_load_a0(c, is_ch);
            }
            return;
        }
        if (c->tok == '=') {
            next_tok(c);
            parse_expr(c);
            int is_ch = emit_var_addr(c, name);
            emit_store_a0(c, is_ch);
            return;
        }
        if (c->tok == TOK_PLUSEQ || c->tok == TOK_MINUSEQ) {
            int is_add = (c->tok == TOK_PLUSEQ);
            next_tok(c);
            parse_expr(c);
            int is_ch = emit_var_addr(c, name);
            emit(c, "  move.l d0,d1\n");
            emit_load_a0(c, is_ch);
            emit(c, is_add ? "  add.l d1,d0\n" : "  sub.l d1,d0\n");
            emit_store_a0(c, is_ch);
            return;
        }
        if (c->tok == TOK_INC || c->tok == TOK_DEC) {
            int is_inc = (c->tok == TOK_INC);
            next_tok(c);
            int is_ch = emit_var_addr(c, name);
            emit_load_a0(c, is_ch);
            emit(c, "  move.l d0,d1\n");
            emit(c, is_inc ? "  addq.l #1,d0\n" : "  subq.l #1,d0\n");
            emit_store_a0(c, is_ch);
            emit(c, "  move.l d1,d0\n");
            return;
        }
        struct cc_var *v = find_local(c, name);
        if (!v) v = find_global(c, name);
        if (v && v->is_arr) {
            emit_var_addr(c, name);
            emit(c, "  move.l a0,d0\n");
            return;
        }
        int is_ch = emit_var_addr(c, name);
        emit_load_a0(c, is_ch);
        return;
    }
    cc_err(c, "unexpected token in expr");
}

static void parse_unary(struct cc_ctx *c)
{
    if (c->tok == '-') { next_tok(c); parse_unary(c); emit(c, "  neg.l d0\n"); return; }
    if (c->tok == '~') { next_tok(c); parse_unary(c); emit(c, "  not.l d0\n"); return; }
    if (c->tok == '!') {
        next_tok(c); parse_unary(c);
        emit(c, "  tst.l d0\n  seq d0\n  andi.l #1,d0\n");
        return;
    }
    if (c->tok == '*') {
        next_tok(c); parse_unary(c);
        emit(c, "  move.l d0,a0\n  move.l (a0),d0\n");
        return;
    }
    if (c->tok == '&' && c->p) {
        next_tok(c);
        if (c->tok != TOK_ID) { cc_err(c, "expected lvalue after &"); return; }
        char name[24];
        size_t nl = strlen(c->tstr);
        if (nl > 23) nl = 23;
        memcpy(name, c->tstr, nl); name[nl] = 0;
        next_tok(c);
        parse_lvalue_addr(c, name);
        emit(c, "  move.l a0,d0\n");
        return;
    }
    parse_primary(c);
}

static void parse_mul(struct cc_ctx *c)
{
    parse_unary(c);
    while (c->tok == '*' || c->tok == '/' || c->tok == '%') {
        int op = c->tok; next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_unary(c);
        emit(c, "  move.l (sp)+,d1\n");
        if (op == '*') emit(c, "  muls d1,d0\n");
        else if (op == '/') emit(c, "  divs d0,d1\n  ext.l d1\n  move.l d1,d0\n");
        else emit(c, "  divs d0,d1\n  swap d1\n  ext.l d1\n  move.l d1,d0\n");
    }
}

static void parse_add(struct cc_ctx *c)
{
    parse_mul(c);
    while (c->tok == '+' || c->tok == '-') {
        int op = c->tok; next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_mul(c);
        emit(c, "  move.l (sp)+,d1\n");
        if (op == '+') emit(c, "  add.l d1,d0\n");
        else           emit(c, "  sub.l d0,d1\n  move.l d1,d0\n");
    }
}

static void parse_shift(struct cc_ctx *c)
{
    parse_add(c);
    while (c->tok == TOK_SHL || c->tok == TOK_SHR) {
        int op = c->tok; next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_add(c);
        emit(c, "  move.l (sp)+,d1\n");
        if (op == TOK_SHL) emit(c, "  lsl.l d0,d1\n  move.l d1,d0\n");
        else               emit(c, "  lsr.l d0,d1\n  move.l d1,d0\n");
    }
}

static void parse_cmp(struct cc_ctx *c)
{
    parse_shift(c);
    while (c->tok == '<' || c->tok == '>' || c->tok == TOK_LE || c->tok == TOK_GE ||
           c->tok == TOK_EQ || c->tok == TOK_NE) {
        int op = c->tok; next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_shift(c);
        emit(c, "  move.l (sp)+,d1\n  cmp.l d0,d1\n");
        if (op == '<')      emit(c, "  slt d0\n");
        else if (op == '>') emit(c, "  sgt d0\n");
        else if (op == TOK_LE) emit(c, "  sle d0\n");
        else if (op == TOK_GE) emit(c, "  sge d0\n");
        else if (op == TOK_EQ) emit(c, "  seq d0\n");
        else                   emit(c, "  sne d0\n");
        emit(c, "  andi.l #1,d0\n");
    }
}

static void parse_band(struct cc_ctx *c)
{
    parse_cmp(c);
    while (c->tok == '&') {
        next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_cmp(c);
        emit(c, "  move.l (sp)+,d1\n  and.l d1,d0\n");
    }
}

static void parse_xor(struct cc_ctx *c)
{
    parse_band(c);
    while (c->tok == '^') {
        next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_band(c);
        emit(c, "  move.l (sp)+,d1\n  eor.l d1,d0\n");
    }
}

static void parse_bor(struct cc_ctx *c)
{
    parse_xor(c);
    while (c->tok == '|') {
        next_tok(c);
        emit(c, "  move.l d0,-(sp)\n");
        parse_xor(c);
        emit(c, "  move.l (sp)+,d1\n  or.l d1,d0\n");
    }
}

static void parse_land(struct cc_ctx *c)
{
    parse_bor(c);
    while (c->tok == TOK_AND) {
        next_tok(c);
        int lfalse = new_lbl(c), lend = new_lbl(c);
        emit(c, "  tst.l d0\n  beq "); emit_lbl(c, lfalse); emit(c, "\n");
        parse_bor(c);
        emit(c, "  tst.l d0\n  sne d0\n  andi.l #1,d0\n  bra "); emit_lbl(c, lend); emit(c, "\n");
        emit_lbl(c, lfalse); emit(c, ":\n  moveq #0,d0\n");
        emit_lbl(c, lend); emit(c, ":\n");
    }
}

static void parse_expr(struct cc_ctx *c)
{
    parse_land(c);
    while (c->tok == TOK_OR) {
        next_tok(c);
        int ltrue = new_lbl(c), lend = new_lbl(c);
        emit(c, "  tst.l d0\n  bne "); emit_lbl(c, ltrue); emit(c, "\n");
        parse_land(c);
        emit(c, "  tst.l d0\n  sne d0\n  andi.l #1,d0\n  bra "); emit_lbl(c, lend); emit(c, "\n");
        emit_lbl(c, ltrue); emit(c, ":\n  moveq #1,d0\n");
        emit_lbl(c, lend); emit(c, ":\n");
    }
}

static void parse_local_decl(struct cc_ctx *c)
{
    int is_ch = (c->tok == TOK_CHAR);
    next_tok(c);
    if (c->tok == TOK_INT || c->tok == TOK_CHAR || c->tok == TOK_SHORT) next_tok(c);
    int is_ptr = 0;
    while (c->tok == '*') { is_ptr = 1; next_tok(c); }
    if (c->tok != TOK_ID) { cc_err(c, "expected variable name"); return; }
    if (c->nlocal >= MAX_LOCALS) { cc_err(c, "too many locals"); return; }
    struct cc_var *v = &c->locals[c->nlocal++];
    memset(v, 0, sizeof *v);
    size_t nl = strlen(c->tstr); if (nl > 23) nl = 23;
    memcpy(v->name, c->tstr, nl);
    v->is_char = (uint8_t)is_ch;
    v->is_ptr = (uint8_t)is_ptr;
    next_tok(c);

    int32_t sz = 4;
    if (c->tok == '[') {
        next_tok(c);
        if (c->tok != TOK_NUM) { cc_err(c, "expected array size"); return; }
        v->is_arr = 1;
        v->arr_len = c->tnum;
        sz = ((is_ch && !is_ptr) ? v->arr_len : v->arr_len * 4);
        sz = (sz + 3) & ~3;
        next_tok(c);
        expect(c, ']', "expected ']'");
    }
    c->local_bytes += sz;
    v->offset = -c->local_bytes;

    if (c->tok == '=') {
        next_tok(c);
        parse_expr(c);
        emit(c, "  lea "); emit_num(c, v->offset); emit(c, "(a6),a0\n");
        emit_store_a0(c, is_ch && !is_ptr);
    }
    expect(c, ';', "expected ';'");
}

static void parse_stmt(struct cc_ctx *c)
{
    if (c->failed) return;
    if (c->tok == '{') {
        next_tok(c);
        while (c->tok != '}' && c->tok != TOK_EOF && !c->failed) parse_stmt(c);
        expect(c, '}', "expected '}'");
        return;
    }
    if (is_type_tok(c->tok)) { parse_local_decl(c); return; }
    if (c->tok == TOK_IF) {
        next_tok(c);
        expect(c, '(', "expected '('");
        parse_expr(c);
        expect(c, ')', "expected ')'");
        int lelse = new_lbl(c), lend = new_lbl(c);
        emit(c, "  tst.l d0\n  beq "); emit_lbl(c, lelse); emit(c, "\n");
        parse_stmt(c);
        if (c->tok == TOK_ELSE) {
            next_tok(c);
            emit(c, "  bra "); emit_lbl(c, lend); emit(c, "\n");
            emit_lbl(c, lelse); emit(c, ":\n");
            parse_stmt(c);
            emit_lbl(c, lend); emit(c, ":\n");
        } else {
            emit_lbl(c, lelse); emit(c, ":\n");
        }
        return;
    }
    if (c->tok == TOK_WHILE) {
        next_tok(c);
        int ltop = new_lbl(c), lbrk = new_lbl(c);
        if (c->loop_depth >= MAX_LOOPS) { cc_err(c, "loop nesting too deep"); return; }
        c->loop_cnt[c->loop_depth] = ltop;
        c->loop_brk[c->loop_depth] = lbrk;
        c->loop_depth++;
        emit_lbl(c, ltop); emit(c, ":\n");
        expect(c, '(', "expected '('");
        parse_expr(c);
        expect(c, ')', "expected ')'");
        emit(c, "  tst.l d0\n  beq "); emit_lbl(c, lbrk); emit(c, "\n");
        parse_stmt(c);
        emit(c, "  bra "); emit_lbl(c, ltop); emit(c, "\n");
        emit_lbl(c, lbrk); emit(c, ":\n");
        c->loop_depth--;
        return;
    }
    if (c->tok == TOK_FOR) {
        next_tok(c);
        expect(c, '(', "expected '('");
        if (c->tok != ';') parse_expr(c);
        expect(c, ';', "expected ';'");
        int ltop = new_lbl(c), lcond = new_lbl(c), lstep = new_lbl(c), lbrk = new_lbl(c);
        if (c->loop_depth >= MAX_LOOPS) { cc_err(c, "loop nesting too deep"); return; }
        c->loop_cnt[c->loop_depth] = lstep;
        c->loop_brk[c->loop_depth] = lbrk;
        c->loop_depth++;
        emit(c, "  bra "); emit_lbl(c, lcond); emit(c, "\n");
        emit_lbl(c, ltop); emit(c, ":\n");
        /* Save step expression text and emit after body */
        const char *step_start = c->p;
        int step_line = c->line;
        /* Skip step until ')' */
        /* Simpler: emit cond, jump to body, wait — bufferless single-pass: emit step before body with jump! */
        (void)step_start; (void)step_line;
        /* Emit: cond -> body -> step -> cond */
        /* Wait: we skipped cond above, so rewind? Even cleaner: we just use the single-pass trick:
         *   parse cond -> jmp body (skipping step)
         *   step: parse step; bra cond
         *   body: parse body; bra step
         *   brk: */
        c->olen = c->olen; /* no-op */
        /* Back up to keep simple: emit step check before cond is wrong; actually jump over step works cleanly! */
        if (c->tok != ';') {
            emit_lbl(c, lcond); emit(c, ":\n");
            parse_expr(c);
            emit(c, "  tst.l d0\n  beq "); emit_lbl(c, lbrk); emit(c, "\n");
        } else {
            emit_lbl(c, lcond); emit(c, ":\n");
        }
        expect(c, ';', "expected ';'");
        int lbody = new_lbl(c);
        emit(c, "  bra "); emit_lbl(c, lbody); emit(c, "\n");
        emit_lbl(c, lstep); emit(c, ":\n");
        if (c->tok != ')') parse_expr(c);
        expect(c, ')', "expected ')'");
        emit(c, "  bra "); emit_lbl(c, lcond); emit(c, "\n");
        emit_lbl(c, lbody); emit(c, ":\n");
        parse_stmt(c);
        emit(c, "  bra "); emit_lbl(c, lstep); emit(c, "\n");
        emit_lbl(c, lbrk); emit(c, ":\n");
        c->loop_depth--;
        return;
    }
    if (c->tok == TOK_BREAK) {
        next_tok(c);
        if (c->loop_depth > 0) { emit(c, "  bra "); emit_lbl(c, c->loop_brk[c->loop_depth - 1]); emit(c, "\n"); }
        expect(c, ';', "expected ';'");
        return;
    }
    if (c->tok == TOK_CONTINUE) {
        next_tok(c);
        if (c->loop_depth > 0) { emit(c, "  bra "); emit_lbl(c, c->loop_cnt[c->loop_depth - 1]); emit(c, "\n"); }
        expect(c, ';', "expected ';'");
        return;
    }
    if (c->tok == TOK_RETURN) {
        next_tok(c);
        if (c->tok != ';') parse_expr(c);
        expect(c, ';', "expected ';'");
        emit(c, "  unlk a6\n  rts\n");
        return;
    }
    if (c->tok == TOK_ASM) {
        next_tok(c);
        expect(c, '(', "expected '('");
        if (c->tok == TOK_STR) { emit(c, "  "); emit(c, c->tstr); emit(c, "\n"); next_tok(c); }
        expect(c, ')', "expected ')'");
        expect(c, ';', "expected ';'");
        return;
    }
    if (c->tok == ';') { next_tok(c); return; }
    parse_expr(c);
    expect(c, ';', "expected ';'");
}

static void emit_runtime(struct cc_ctx *c)
{
    emit(c,
        ".text\n"
        "  jmp _v2x_entry\n"
        "_v2x_entry:\n"
        "  move.l 4(sp),_v2os\n"
        "  move.l 8(sp),-(sp)\n"
        "  jsr _f_main\n"
        "  addq.l #4,sp\n"
        "  rts\n"
        "_f_putc:\n  movea.l _v2os,a0\n  movea.l 4(a0),a0\n  jmp (a0)\n"
        "_f_puts:\n  movea.l _v2os,a0\n  movea.l 8(a0),a0\n  jmp (a0)\n"
        "_f_print_hex:\n  movea.l _v2os,a0\n  movea.l 12(a0),a0\n  jmp (a0)\n"
        "_f_print_dec:\n  movea.l _v2os,a0\n  movea.l 16(a0),a0\n  jmp (a0)\n"
        "_f_clear:\n  movea.l _v2os,a0\n  movea.l 20(a0),a0\n  jmp (a0)\n"
        "_f_getkey:\n  movea.l _v2os,a0\n  movea.l 28(a0),a0\n  jmp (a0)\n"
        "_f_waitkey:\n  movea.l _v2os,a0\n  movea.l 32(a0),a0\n  jmp (a0)\n"
        "_f_rtc_now:\n  movea.l _v2os,a0\n  movea.l 72(a0),a0\n  jmp (a0)\n"
        "_f_open:\n  movea.l _v2os,a0\n  movea.l 80(a0),a0\n  jmp (a0)\n"
        "_f_close:\n  movea.l _v2os,a0\n  movea.l 84(a0),a0\n  jmp (a0)\n"
        "_f_read:\n  movea.l _v2os,a0\n  movea.l 88(a0),a0\n  jmp (a0)\n"
        "_f_write:\n  movea.l _v2os,a0\n  movea.l 92(a0),a0\n  jmp (a0)\n"
        "_f_unlink:\n  movea.l _v2os,a0\n  movea.l 100(a0),a0\n  jmp (a0)\n"
    );
}

static void parse_toplevel(struct cc_ctx *c)
{
    while (c->tok != TOK_EOF && !c->failed) {
        if (!is_type_tok(c->tok)) { cc_err(c, "expected type"); return; }
        int is_ch = (c->tok == TOK_CHAR);
        next_tok(c);
        if (c->tok == TOK_INT || c->tok == TOK_CHAR || c->tok == TOK_SHORT) next_tok(c);
        int is_ptr = 0;
        while (c->tok == '*') { is_ptr = 1; next_tok(c); }
        if (c->tok != TOK_ID) { cc_err(c, "expected identifier"); return; }
        char name[24];
        size_t nl = strlen(c->tstr); if (nl > 23) nl = 23;
        memcpy(name, c->tstr, nl); name[nl] = 0;
        next_tok(c);

        if (c->tok == '(') {
            /* Function definition */
            next_tok(c);
            c->nlocal = 0;
            c->local_bytes = 0;
            int arg_off = 8;
            while (c->tok != ')' && c->tok != TOK_EOF && !c->failed) {
                if (c->tok == TOK_VOID) { next_tok(c); if (c->tok == ')') break; }
                int ach = (c->tok == TOK_CHAR);
                if (is_type_tok(c->tok)) next_tok(c);
                int aptr = 0;
                while (c->tok == '*') { aptr = 1; next_tok(c); }
                if (c->tok == TOK_ID && c->nlocal < MAX_LOCALS) {
                    struct cc_var *v = &c->locals[c->nlocal++];
                    memset(v, 0, sizeof *v);
                    size_t an = strlen(c->tstr); if (an > 23) an = 23;
                    memcpy(v->name, c->tstr, an);
                    v->is_char = (uint8_t)ach;
                    v->is_ptr = (uint8_t)aptr;
                    v->offset = arg_off;
                    arg_off += 4;
                    next_tok(c);
                }
                if (c->tok == ',') next_tok(c);
                else break;
            }
            expect(c, ')', "expected ')'");
            if (c->tok == ';') { next_tok(c); continue; }  /* forward decl */

            emit(c, "_f_"); emit(c, name); emit(c, ":\n");
            /* Reserve room to patch link frame size? Use a generous fixed 128-byte frame! */
            emit(c, "  link a6,#-128\n");
            parse_stmt(c);
            emit(c, "  unlk a6\n  rts\n");
        } else {
            /* Global variable / array */
            if (c->nglobal >= MAX_GLOBALS) { cc_err(c, "too many globals"); return; }
            struct cc_var *g = &c->globals[c->nglobal++];
            memset(g, 0, sizeof *g);
            memcpy(g->name, name, nl + 1);
            g->is_char = (uint8_t)is_ch;
            g->is_ptr = (uint8_t)is_ptr;
            if (c->tok == '[') {
                next_tok(c);
                if (c->tok != TOK_NUM) { cc_err(c, "expected array size"); return; }
                g->is_arr = 1;
                g->arr_len = c->tnum;
                next_tok(c);
                expect(c, ']', "expected ']'");
            }
            expect(c, ';', "expected ';'");
        }
    }
}

static void emit_data(struct cc_ctx *c)
{
    emit(c, ".data\n.even\n_v2os:\n  .long 0\n");
    for (int i = 0; i < c->nglobal; i++) {
        struct cc_var *g = &c->globals[i];
        emit(c, ".even\n_g_"); emit(c, g->name); emit(c, ":\n  .space ");
        int32_t sz = g->is_arr ? (g->is_char ? g->arr_len : g->arr_len * 4) : 4;
        emit_num(c, sz);
        emit(c, "\n");
    }
    for (int i = 0; i < c->nstr; i++) {
        emit(c, ".even\n");
        emit_lbl(c, c->strs[i].id);
        emit(c, ":\n  .asciz \"");
        for (const char *s = c->strs[i].text; *s; s++) {
            if (*s == '\n') emit(c, "\\n");
            else if (*s == '\r') emit(c, "\\r");
            else if (*s == '\t') emit(c, "\\t");
            else if (*s == '"') emit(c, "\\\"");
            else { char ch[2] = { *s, 0 }; emit(c, ch); }
        }
        emit(c, "\"\n");
    }
}

int cmd_cc(int argc, char **argv)
{
    int emit_asm_only = 0;
    const char *src_path = 0;
    const char *out_path = "/home/a.v2x";

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-S")) emit_asm_only = 1;
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out_path = argv[++i];
        else if (!src_path) src_path = argv[i];
    }
    if (!src_path) { out_puts("usage: cc [-S] SRC.C [-o OUT.V2X]\n"); return 1; }

    uint8_t *arena = (uint8_t *)(uintptr_t)exec_area_start();
    char *src = (char *)arena;
    char *asm_buf = (char *)(arena + CC_SRC_CAP);
    uint8_t *v2x = arena + CC_SRC_CAP + CC_ASM_CAP;
    uint8_t *tables = arena + 150000u;

    int fd = vfs_open(src_path, VFS_O_RDONLY);
    if (fd < 0) { vfs_status(fd); return 1; }
    uint32_t slen = 0;
    while (slen < CC_SRC_CAP - 1) {
        int got = vfs_read(fd, src + slen, CC_SRC_CAP - 1 - slen);
        if (got <= 0) break;
        slen += (uint32_t)got;
    }
    vfs_close(fd);
    src[slen] = 0;

    static struct cc_ctx c;
    memset(&c, 0, sizeof c);
    c.src = src;
    c.p = src;
    c.line = 1;
    c.out = asm_buf;
    c.ocap = CC_ASM_CAP;
    c.globals = (struct cc_var *)tables;
    c.locals  = (struct cc_var *)(tables + MAX_GLOBALS * sizeof(struct cc_var));
    c.macros  = (struct cc_macro *)(tables + (MAX_GLOBALS + MAX_LOCALS) * sizeof(struct cc_var));
    c.strs    = (struct cc_str *)((uint8_t *)c.macros + MAX_MACROS * sizeof(struct cc_macro));

    emit_runtime(&c);
    next_tok(&c);
    parse_toplevel(&c);
    if (c.failed) {
        out_puts("cc: "); out_puts(c.err); out_putc('\n');
        return 1;
    }
    emit_data(&c);
    if (c.failed) {
        out_puts("cc: "); out_puts(c.err); out_putc('\n');
        return 1;
    }

    if (emit_asm_only) {
        out_puts(asm_buf);
        return 0;
    }

    char aerr[80];
    uint32_t out_len = 0;
    if (as68k_assemble_buf(asm_buf, c.olen, v2x, CC_V2X_CAP, &out_len, aerr, sizeof aerr) != 0) {
        out_puts("cc/as: "); out_puts(aerr); out_putc('\n');
        return 1;
    }
    int r = vfs_write_all(out_path, v2x, out_len);
    if (r) { vfs_status(r); return 1; }
    out_puts("ok "); out_dec(out_len); out_puts(" B -> "); out_puts(out_path); out_putc('\n');
    return 0;
}
