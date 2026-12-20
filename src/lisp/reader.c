/*
 * reader.c - the Scheme reader.
 */
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "lisp/lisp.h"

#define TOKEN_MAX 128

static value read_datum(value port);

static int is_delim(int c)
{
    return c < 0 || isspace(c) || c == '(' || c == ')' || c == '[' ||
           c == ']' || c == '"' || c == ';' || c == '\'' || c == '`' ||
           c == ',';
}

static int skip_ws(value port)
{
    for (;;) {
        int c = port_peek_char(port);
        if (c < 0)
            return -1;
        if (isspace(c)) {
            port_read_char(port);
            continue;
        }
        if (c == ';') {
            while ((c = port_read_char(port)) >= 0 && c != '\n')
                ;
            continue;
        }
        return c;
    }
}

static int read_escape(value port)
{
    int c = port_read_char(port);
    if (c < 0)
        return -1;
    switch (c) {
    case 'n': return '\n';
    case 't': return '\t';
    case 'r': return '\r';
    case 'a': return 7;
    case 'b': return 8;
    case '0': return 0;
    case 'x': {
        int v = 0;
        for (;;) {
            int d = port_read_char(port);
            if (d == ';')
                return v;
            if (d < 0)
                return -1;
            v = v * 16 + (isdigit(d) ? d - '0' : (tolower(d) - 'a' + 10));
        }
    }
    default:
        return c;
    }
}

static value read_string(value port)
{
    uint32_t cap = 64, len = 0;
    value buf = make_bytevector(cap);

    for (;;) {
        int c = port_read_char(port);
        if (c < 0) {
            L.read_incomplete = 1;
            return S_INCOMPLETE;
        }
        if (c == '"')
            break;
        if (c == '\\') {
            c = read_escape(port);
            if (c < 0) {
                L.read_incomplete = 1;
                return S_INCOMPLETE;
            }
        }
        if (len == cap) {
            value nb = make_bytevector(cap * 2);
            memcpy(BV_BYTES(nb), BV_BYTES(buf), len);
            buf = nb;
            cap *= 2;
        }
        BV_BYTES(buf)[len++] = (uint8_t)c;
    }
    return make_string((const char *)BV_BYTES(buf), len);
}

/*
 * Read the rest of a token into buf.  Returns the length, or -1 if the token
 * is too long.  Stops at a delimiter or EOF.
 */
static int read_token(value port, char *buf, int max)
{
    int n = 0;
    for (;;) {
        int c = port_peek_char(port);
        if (is_delim(c))
            break;
        port_read_char(port);
        if (n >= max - 1)
            return -1;
        buf[n++] = (char)c;
    }
    buf[n] = '\0';
    return n;
}

int lisp_parse_number(const char *tok, size_t len, value *out)
{
    int radix = 10;    size_t i = 0;

    while (i + 1 < len && tok[i] == '#') {
        char c = (char)tolower((unsigned char)tok[i + 1]);
        if (c == 'x') radix = 16;
        else if (c == 'b') radix = 2;
        else if (c == 'o') radix = 8;
        else if (c == 'd') radix = 10;
        else if (c == 'e' || c == 'i') ; /* exactness: best effort */
        else return 0;
        i += 2;
    }
    if (i >= len)
        return 0;

    const char *t = tok + i;
    size_t n = len - i;

    if (radix == 10 && n == 6) {
        if (memcmp(t, "+inf.0", 6) == 0) { *out = make_flonum(1.0 / 0.0); return 1; }
        if (memcmp(t, "-inf.0", 6) == 0) { *out = make_flonum(-1.0 / 0.0); return 1; }
    }
    if (radix == 10 && n == 6 && memcmp(t, "+nan.0", 6) == 0) {
        *out = make_flonum(0.0 / 0.0);
        return 1;
    }

    int is_float = 0;
    if (radix == 10) {
        for (size_t j = 0; j < n; j++) {
            if (t[j] == '.' || t[j] == 'e' || t[j] == 'E') {
                is_float = 1;
                break;
            }
        }
    }

    char buf[TOKEN_MAX + 1];
    if (n >= sizeof(buf))
        return 0;
    memcpy(buf, t, n);
    buf[n] = '\0';

    if (radix == 10 && n > 0 && (t[0] == '.')) {
        /* ".5" is fine for strtod but a bare "." is not a number */
        if (n == 1)
            return 0;
    }

    if (is_float) {
        char *end;
        double d = strtod(buf, &end);
        if (*end != '\0' || end == buf)
            return 0;
        *out = make_flonum(d);
        return 1;
    }

    char *end;
    long long ll = strtoll(buf, &end, radix);
    if (*end != '\0' || end == buf)
        return 0;
    *out = make_integer((int64_t)ll);
    return 1;
}

static value read_atom(value port)
{
    char tok[TOKEN_MAX];
    int n = read_token(port, tok, sizeof(tok));
    if (n < 0)
        lisp_read_error("read: token too long");
    if (n == 0)
        lisp_read_error("read: unexpected character");

    value num;
    if (lisp_parse_number(tok, (size_t)n, &num))
        return num;
    return lisp_intern(tok);
}

static value read_list(value port)
{
    value head = S_NIL;
    value tail = S_NIL;

    for (;;) {
        int c = skip_ws(port);
        if (c < 0) {
            L.read_incomplete = 1;
            return S_INCOMPLETE;
        }
        if (c == ')' || c == ']') {
            port_read_char(port);
            return head;
        }
        if (c == '.') {
            port_read_char(port);
            int n = port_peek_char(port);
            if (!is_delim(n)) {
                /* it was a token like ".5" or "...": read the rest and
                   dispatch as a number or symbol */
                char tok[TOKEN_MAX];
                tok[0] = '.';
                int len = read_token(port, tok + 1, (int)sizeof(tok) - 1);
                if (len < 0)
                    lisp_read_error("read: token too long");
                int total = len + 1;
                value item;
                if (!lisp_parse_number(tok, (size_t)total, &item))
                    item = lisp_intern(tok);
                value cell = cons(item, S_NIL);
                if (tail == S_NIL) head = cell; else SET_CDR(tail, cell);
                tail = cell;
                continue;
            }
            value last = read_datum(port);
            if (last == S_INCOMPLETE || last == S_EOF) {
                L.read_incomplete = 1;
                return S_INCOMPLETE;
            }
            int c2 = skip_ws(port);
            if (c2 != ')' && c2 != ']')
                lisp_read_error("read: bad dotted list");
            port_read_char(port);
            if (tail == S_NIL)
                return last;
            SET_CDR(tail, last);
            return head;
        }

        value item = read_datum(port);
        if (item == S_INCOMPLETE || item == S_EOF) {
            L.read_incomplete = 1;
            return S_INCOMPLETE;
        }
        value cell = cons(item, S_NIL);
        if (tail == S_NIL)
            head = cell;
        else
            SET_CDR(tail, cell);
        tail = cell;
    }
}

static value list_to_vector(value list)
{
    int n = lisp_list_length(list);
    if (n < 0)
        lisp_read_error("read: bad vector");
    value v = make_vector((uint32_t)n);
    for (int i = 0; i < n; i++, list = CDR(list))
        VEC_SET(v, i, CAR(list));
    return v;
}

static value list_to_bytevector(value list)
{
    int n = lisp_list_length(list);
    if (n < 0)
        lisp_read_error("read: bad bytevector");
    value v = make_bytevector((uint32_t)n);
    for (int i = 0; i < n; i++, list = CDR(list)) {
        value x = CAR(list);
        if (!IS_FIXNUM(x) || FIXNUM_VAL(x) < 0 || FIXNUM_VAL(x) > 255)
            lisp_read_error("read: bytevector element out of range");
        BV_BYTES(v)[i] = (uint8_t)FIXNUM_VAL(x);
    }
    return v;
}

static int read_char_literal(value port)
{
    int c = port_read_char(port);
    if (c < 0)
        return -1;
    if (!isalnum(c)) {
        /* #\( #\space-ish single non-alnum char */
        return c;
    }
    char name[TOKEN_MAX];
    int n = 0;
    name[n++] = (char)c;
    while (n < TOKEN_MAX - 1) {
        int d = port_peek_char(port);
        if (is_delim(d))
            break;
        name[n++] = (char)port_read_char(port);
    }
    name[n] = '\0';
    if (n == 1)
        return name[0];
    if (strcmp(name, "space") == 0) return ' ';
    if (strcmp(name, "newline") == 0) return '\n';
    if (strcmp(name, "tab") == 0) return '\t';
    if (strcmp(name, "return") == 0) return '\r';
    if (strcmp(name, "nul") == 0) return 0;
    if (strcmp(name, "alarm") == 0) return 7;
    if (strcmp(name, "backspace") == 0) return 8;
    if (strcmp(name, "delete") == 0) return 127;
    if (strcmp(name, "escape") == 0) return 27;
    if (name[0] == 'x') {
        int v = 0;
        for (int i = 1; i < n; i++) {
            unsigned char d = (unsigned char)name[i];
            v = v * 16 + (isdigit(d) ? d - '0' : tolower(d) - 'a' + 10);
        }
        return v;
    }
    lisp_read_error("read: unknown character name #\\%s", name);
}

static value read_hash_body(value port, int c2)
{
    if (c2 == '(') {
        value l = read_list(port);
        return l == S_INCOMPLETE ? l : list_to_vector(l);
    }
    if (c2 == 'u') {
        if (port_read_char(port) != '8' || port_read_char(port) != '(')
            lisp_read_error("read: expected #u8(");
        value l = read_list(port);
        return l == S_INCOMPLETE ? l : list_to_bytevector(l);
    }
    if (c2 == '\\') {
        int ch = read_char_literal(port);
        if (ch < 0) {
            L.read_incomplete = 1;
            return S_INCOMPLETE;
        }
        return CHAR(ch);
    }
    if (c2 == 't' || c2 == 'f') {
        char tok[TOKEN_MAX];
        tok[0] = (char)c2;
        int n = read_token(port, tok + 1, (int)sizeof(tok) - 1);
        if (n < 0)
            lisp_read_error("read: token too long");
        n++;
        if ((tok[0] == 't' && (n == 1 || strcmp(tok, "true") == 0)))
            return S_TRUE;
        if ((tok[0] == 'f' && (n == 1 || strcmp(tok, "false") == 0)))
            return S_FALSE;
        lisp_read_error("read: bad boolean literal");
    }
    if (c2 == 'x' || c2 == 'b' || c2 == 'o' || c2 == 'd' || c2 == 'e' ||
        c2 == 'i') {
        char tok[TOKEN_MAX];
        tok[0] = '#';
        tok[1] = (char)c2;
        int n = read_token(port, tok + 2, (int)sizeof(tok) - 2);
        if (n < 0)
            lisp_read_error("read: token too long");
        n += 2;
        value num;
        if (!lisp_parse_number(tok, (size_t)n, &num))
            lisp_read_error("read: bad number literal");
        return num;
    }
    lisp_read_error("read: unsupported # syntax");
}

static value read_datum(value port)
{
    for (;;) {
        int c = skip_ws(port);
        if (c < 0)
            return S_EOF;

        if (c == '#') {
            port_read_char(port);
            int c2 = port_read_char(port);
            if (c2 < 0) {
                L.read_incomplete = 1;
                return S_INCOMPLETE;
            }
            if (c2 == ';') {
                value ignored = read_datum(port);
                if (ignored == S_INCOMPLETE)
                    return S_INCOMPLETE;
                continue;
            }
            if (c2 == '|') {
                int depth = 1;
                while (depth > 0) {
                    int d = port_read_char(port);
                    if (d < 0) {
                        L.read_incomplete = 1;
                        return S_INCOMPLETE;
                    }
                    if (d == '#' && port_peek_char(port) == '|') {
                        port_read_char(port);
                        depth++;
                    } else if (d == '|' && port_peek_char(port) == '#') {
                        port_read_char(port);
                        depth--;
                    }
                }
                continue;
            }
            if (c2 == '!') {
                while ((c2 = port_read_char(port)) >= 0 && c2 != '\n')
                    ;
                continue;
            }
            return read_hash_body(port, c2);
        }

        if (c == '(' || c == '[') {
            port_read_char(port);
            return read_list(port);
        }
        if (c == ')' || c == ']') {
            port_read_char(port);
            lisp_read_error("read: unexpected ')'");
        }
        if (c == '\'') {
            port_read_char(port);
            value d = read_datum(port);
            if (d == S_INCOMPLETE || d == S_EOF) {
                L.read_incomplete = 1;
                return S_INCOMPLETE;
            }
            return cons(S_QUOTE, cons(d, S_NIL));
        }
        if (c == '`') {
            port_read_char(port);
            value d = read_datum(port);
            if (d == S_INCOMPLETE || d == S_EOF) {
                L.read_incomplete = 1;
                return S_INCOMPLETE;
            }
            return cons(S_QQ, cons(d, S_NIL));
        }
        if (c == ',') {
            port_read_char(port);
            value sym = S_UNQUOTE;
            if (port_peek_char(port) == '@') {
                port_read_char(port);
                sym = S_UNQUOTE_SPLICING;
            }
            value d = read_datum(port);
            if (d == S_INCOMPLETE || d == S_EOF) {
                L.read_incomplete = 1;
                return S_INCOMPLETE;
            }
            return cons(sym, cons(d, S_NIL));
        }
        if (c == '"') {
            port_read_char(port);
            return read_string(port);
        }
        return read_atom(port);
    }
}

value lisp_read(value port)
{
    return lisp_read_located(port, NULL, NULL);
}

value lisp_read_located(value port, int *line, int *col)
{
    L.read_incomplete = 0;
    int c = skip_ws(port);
    if (line)
        *line = (int)PORT_LINE(port);
    if (col)
        *col = (int)PORT_COL(port);
    if (c < 0)
        return S_EOF;
    value v = read_datum(port);
    if (v == S_INCOMPLETE)
        return S_INCOMPLETE;
    return v;
}

value lisp_read_string(const char *s)
{
    value port = make_string_input_port(s, strlen(s));
    return lisp_read(port);
}
