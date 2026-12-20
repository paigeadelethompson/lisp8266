/*
 * printer.c - write/display.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "lisp/lisp.h"

#define PRINT_MAX_DEPTH 64
#define PRINT_MAX_ELEMS 4096

static void print_value(value v, value port, int display, int depth);

static void put_cstr(value port, const char *s)
{
    port_write_bytes(port, s, strlen(s));
}

static void print_char(value port, int c, int display)
{
    if (display) {
        port_write_char(port, c);
        return;
    }
    char buf[16];
    switch (c) {
    case ' ': put_cstr(port, "#\\space"); return;
    case '\n': put_cstr(port, "#\\newline"); return;
    case '\t': put_cstr(port, "#\\tab"); return;
    case '\r': put_cstr(port, "#\\return"); return;
    case 0: put_cstr(port, "#\\nul"); return;
    default:
        break;
    }
    if (c >= 33 && c < 127) {
        buf[0] = '#';
        buf[1] = '\\';
        buf[2] = (char)c;
        buf[3] = 0;
        put_cstr(port, buf);
    } else {
        snprintf(buf, sizeof(buf), "#\\x%x", c);
        put_cstr(port, buf);
    }
}

static void print_string(value port, value s, int display)
{
    uint32_t len = STR_LEN(s);
    char *p = STR_BYTES(s);
    if (display) {
        port_write_bytes(port, p, len);
        return;
    }
    port_write_char(port, '"');
    for (uint32_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)p[i];
        switch (c) {
        case '"': put_cstr(port, "\\\""); break;
        case '\\': put_cstr(port, "\\\\"); break;
        case '\n': put_cstr(port, "\\n"); break;
        case '\t': put_cstr(port, "\\t"); break;
        case '\r': put_cstr(port, "\\r"); break;
        default:
            if (c < 32 || c == 127) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\x%x;", c);
                put_cstr(port, buf);
            } else {
                port_write_char(port, c);
            }
        }
    }
    port_write_char(port, '"');
}

static void print_number(value port, value v)
{
    char buf[40];
    if (IS_FIXNUM(v)) {
        snprintf(buf, sizeof(buf), "%ld", (long)FIXNUM_VAL(v));
    } else if (VTYPE(v) == T_INTEGER) {
        snprintf(buf, sizeof(buf), "%ld", (long)INT_VAL(v));
    } else {
        double d = flonum_get(v);
        if (isnan(d)) {
            strcpy(buf, "+nan.0");
        } else if (isinf(d)) {
            strcpy(buf, d > 0 ? "+inf.0" : "-inf.0");
        } else {
            snprintf(buf, sizeof(buf), "%.15g", d);
            if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'E'))
                strcat(buf, ".0");
        }
    }
    put_cstr(port, buf);
}

static void print_pair(value v, value port, int display, int depth)
{
    int elems = 0;
    port_write_char(port, '(');
    for (;;) {
        print_value(CAR(v), port, display, depth + 1);
        v = CDR(v);
        elems++;
        if (v == S_NIL)
            break;
        if (!IS_PTR(v) || VTYPE(v) != T_PAIR) {
            put_cstr(port, " . ");
            print_value(v, port, display, depth + 1);
            break;
        }
        if (elems > PRINT_MAX_ELEMS) {
            put_cstr(port, " ...");
            break;
        }
        port_write_char(port, ' ');
    }
    port_write_char(port, ')');
}

static void print_value(value v, value port, int display, int depth)
{
    if (depth > PRINT_MAX_DEPTH) {
        put_cstr(port, "...");
        return;
    }

    if (IS_FIXNUM(v) || (IS_PTR(v) && (VTYPE(v) == T_FLONUM ||
                                      VTYPE(v) == T_INTEGER))) {
        print_number(port, v);
        return;
    }
    if (IS_CHAR(v)) {
        print_char(port, CHAR_VAL(v), display);
        return;
    }
    if (IS_SPECIAL(v)) {
        switch ((int)(v >> 2)) {
        case SP_NIL: put_cstr(port, "()"); return;
        case SP_FALSE: put_cstr(port, "#f"); return;
        case SP_TRUE: put_cstr(port, "#t"); return;
        case SP_EOF: put_cstr(port, "#<eof>"); return;
        case SP_VOID: put_cstr(port, "#<void>"); return;
        case SP_UNDEFINED: put_cstr(port, "#<undefined>"); return;
        case SP_UNBOUND: put_cstr(port, "#<unbound>"); return;
        case SP_INCOMPLETE: put_cstr(port, "#<incomplete>"); return;
        default: put_cstr(port, "#<special>"); return;
        }
    }

    switch (VTYPE(v)) {
    case T_PAIR:
        print_pair(v, port, display, depth);
        break;
    case T_SYMBOL:
        port_write_bytes(port, SYM_NAME(v), SYM_NAME_LEN(v));
        break;
    case T_STRING:
        print_string(port, v, display);
        break;
    case T_VECTOR: {
        put_cstr(port, "#(");
        uint32_t n = VEC_LEN(v);
        for (uint32_t i = 0; i < n; i++) {
            if (i) port_write_char(port, ' ');
            print_value(VEC_REF(v, i), port, display, depth + 1);
        }
        port_write_char(port, ')');
        break;
    }
    case T_BYTEVECTOR: {
        put_cstr(port, "#u8(");
        uint32_t n = BV_LEN(v);
        for (uint32_t i = 0; i < n; i++) {
            char buf[8];
            snprintf(buf, sizeof(buf), i ? " %u" : "%u", BV_BYTES(v)[i]);
            put_cstr(port, buf);
        }
        port_write_char(port, ')');
        break;
    }
    case T_CLOSURE:
        put_cstr(port, "#<procedure>");
        break;
    case T_PRIMITIVE: {
        const LispPrim *d = PRIM_DEF(v);
        put_cstr(port, "#<primitive ");
        put_cstr(port, d->name);
        port_write_char(port, '>');
        break;
    }
    case T_ENV:
        put_cstr(port, "#<environment>");
        break;
    case T_PORT: {
        int k = (int)PORT_KIND(v);
        put_cstr(port, k == PORT_CONSOLE_IN || k == PORT_FILE_IN ||
                        k == PORT_STRING_IN
                     ? "#<input-port>" : "#<output-port>");
        break;
    }
    case T_ERROR:
        put_cstr(port, "#<error ");
        print_value(ERR_MSG(v), port, 1, depth + 1);
        put_cstr(port, ">");
        break;
    case T_PROMISE:
        put_cstr(port, "#<promise>");
        break;
    case T_CONTINUATION:
        put_cstr(port, "#<continuation>");
        break;
    case T_MACRO:
        put_cstr(port, "#<macro>");
        break;
    case T_SYNTAX:
        put_cstr(port, "#<syntax>");
        break;
    case T_ALIAS:
        print_value(ALIAS_TARGET(v), port, display, depth + 1);
        break;
    case T_LOC:
        put_cstr(port, "#<location ");
        print_value(LOC_FILE(v), port, display, depth + 1);
        {
            char buf[32];
            snprintf(buf, sizeof(buf), ":%d:%d>", LOC_LINE(v), LOC_COL(v));
            put_cstr(port, buf);
        }
        break;
    case T_VALUES: {
        put_cstr(port, "#<values");
        uint32_t n = VALUES_COUNT(v);
        for (uint32_t i = 0; i < n; i++) {
            port_write_char(port, ' ');
            print_value(VALUES_REF(v, i), port, display, depth + 1);
        }
        port_write_char(port, '>');
        break;
    }
    default:
        put_cstr(port, "#<object>");
        break;
    }
}

void lisp_write(value v, value port, int display)
{
    print_value(v, port, display, 0);
}
