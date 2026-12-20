/*
 * port.c - ports (console, file, string) and the I/O primitives.
 */
#include <string.h>

#include "lisp/lisp.h"

#define PORT_NO_PEEK (-2)
#define ARG(i) lisp_arg(args, i)

static int need_index(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected a non-negative integer", who);
    intptr_t i = FIXNUM_VAL(v);
    if (i < 0 || i > 0x7FFFFFFF)
        lisp_error("%s: index out of range", who);
    return (int)i;
}

static value need_bytevector(value v, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_BYTEVECTOR)
        lisp_error("%s: expected a bytevector", who);
    return v;
}

/* ------------------------------------------------------------------ */
/* Port objects                                                        */
/* ------------------------------------------------------------------ */

value make_port(int kind, int fd)
{
    value p = lisp_alloc(T_PORT, 9);
    PORT_KIND(p) = (value)kind;
    PORT_FD(p) = (value)fd;
    PORT_BUF(p) = S_NIL;
    PORT_LEN(p) = 0;
    PORT_POS(p) = 0;
    PORT_PEEK(p) = (value)PORT_NO_PEEK;
    PORT_OPEN(p) = S_TRUE;
    PORT_LINE(p) = 1;
    PORT_COL(p) = 0;
    return p;
}

value make_string_input_port(const char *s, size_t len)
{
    value p = make_port(PORT_STRING_IN, -1);
    value bv = make_bytevector((uint32_t)len);
    if (len)
        memcpy(BV_BYTES(bv), s, len);
    PORT_BUF(p) = bv;
    PORT_LEN(p) = (value)len;
    return p;
}

value make_string_output_port(void)
{
    return make_port(PORT_STRING_OUT, -1);
}

static int port_raw_read(value p)
{
    unsigned char c;
    switch ((int)PORT_KIND(p)) {
    case PORT_CONSOLE_IN:
        return lisp_plat_console_read(&c, 1) == 1 ? c : -1;
    case PORT_FILE_IN:
        return lisp_plat_read((int)PORT_FD(p), &c, 1) == 1 ? c : -1;
    case PORT_STRING_IN:
    case PORT_BV_IN:
        if ((uint32_t)PORT_POS(p) < (uint32_t)PORT_LEN(p))
            return BV_BYTES(PORT_BUF(p))[PORT_POS(p)++];
        return -1;
    default:
        lisp_error("read: port is not an input port");
    }
}

int port_read_char(value p)
{
    int c;
    if (PORT_PEEK(p) != (value)PORT_NO_PEEK) {
        c = (int)PORT_PEEK(p);
        PORT_PEEK(p) = (value)PORT_NO_PEEK;
    } else {
        c = port_raw_read(p);
    }
    /* Track the source position of input ports for error locations. */
    if (c >= 0) {
        if (c == '\n') {
            PORT_LINE(p)++;
            PORT_COL(p) = 0;
        } else {
            PORT_COL(p)++;
        }
    }
    return c;
}

int port_peek_char(value p)
{
    if (PORT_PEEK(p) == (value)PORT_NO_PEEK)
        PORT_PEEK(p) = (value)port_raw_read(p);
    return (int)PORT_PEEK(p);
}

static void string_out_reserve(value p, uint32_t extra)
{
    uint32_t needed = (uint32_t)PORT_POS(p) + extra;
    uint32_t cap = PORT_BUF(p) == S_NIL ? 0 : BV_LEN(PORT_BUF(p));
    if (needed <= cap)
        return;
    uint32_t newcap = cap ? cap * 2 : 64;
    while (newcap < needed)
        newcap *= 2;
    value nb = make_bytevector(newcap);
    if (PORT_LEN(p))
        memcpy(BV_BYTES(nb), BV_BYTES(PORT_BUF(p)), (size_t)PORT_LEN(p));
    PORT_BUF(p) = nb;
}

void port_write_char(value p, int ch)
{
    unsigned char c = (unsigned char)ch;
    switch ((int)PORT_KIND(p)) {
    case PORT_CONSOLE_OUT:
        lisp_plat_console_write(&c, 1);
        break;
    case PORT_FILE_OUT:
        lisp_plat_write((int)PORT_FD(p), &c, 1);
        break;
    case PORT_STRING_OUT:
    case PORT_BV_OUT:
        string_out_reserve(p, 1);
        BV_BYTES(PORT_BUF(p))[PORT_POS(p)] = c;
        PORT_POS(p)++;
        PORT_LEN(p) = PORT_POS(p);
        break;
    default:
        lisp_error("write: port is not an output port");
    }
}

void port_write_bytes(value p, const void *bytes, size_t n)
{
    if (!n)
        return;
    switch ((int)PORT_KIND(p)) {
    case PORT_CONSOLE_OUT:
        lisp_plat_console_write(bytes, (int)n);
        break;
    case PORT_FILE_OUT:
        lisp_plat_write((int)PORT_FD(p), bytes, (int)n);
        break;
    case PORT_STRING_OUT:
    case PORT_BV_OUT:
        string_out_reserve(p, (uint32_t)n);
        memcpy(BV_BYTES(PORT_BUF(p)) + PORT_POS(p), bytes, n);
        PORT_POS(p) += (value)n;
        PORT_LEN(p) = PORT_POS(p);
        break;
    default:
        lisp_error("write: port is not an output port");
    }
}

void port_flush(value p)
{
    (void)p;
}

int port_close(value p)
{
    int fd = (int)PORT_FD(p);
    if (fd >= 0 && ((int)PORT_KIND(p) == PORT_FILE_IN ||
                    (int)PORT_KIND(p) == PORT_FILE_OUT)) {
        lisp_plat_close(fd);
        PORT_FD(p) = (value)-1;
    }
    PORT_OPEN(p) = S_FALSE;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static value check_port(value v, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_PORT)
        lisp_error("%s: expected a port", who);
    return v;
}

static value opt_port(value args, int idx, value dflt)
{
    while (idx-- > 0) {
        if (!IS_PTR(args) || VTYPE(args) != T_PAIR)
            return dflt;
        args = CDR(args);
    }
    if (IS_PTR(args) && VTYPE(args) == T_PAIR)
        return CAR(args);
    return dflt;
}

static void path_arg(value v, char *buf, size_t n, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_STRING)
        lisp_error("%s: expected a string path", who);
    size_t len = STR_LEN(v);
    if (len >= n)
        lisp_error("%s: path too long", who);
    memcpy(buf, STR_BYTES(v), len);
    buf[len] = '\0';
}

/* ------------------------------------------------------------------ */
/* Primitives                                                          */
/* ------------------------------------------------------------------ */

static value prim_current_input(value args)
{
    (void)args;
    return L.cur_in;
}

static value prim_current_output(value args)
{
    (void)args;
    return L.cur_out;
}

static value prim_current_error(value args)
{
    (void)args;
    return L.cur_err;
}

static value prim_open_input_file(value args)
{
    char path[256];
    path_arg(CAR(args), path, sizeof(path), "open-input-file");
    int fd = lisp_plat_open(path, 0, 0);
    if (fd < 0)
        lisp_file_error("open-input-file: cannot open %s", path);
    return make_port(PORT_FILE_IN, fd);
}

static value prim_open_output_file(value args)
{
    char path[256];
    path_arg(CAR(args), path, sizeof(path), "open-output-file");
    int append = 0;
    if (CDR(args) != S_NIL)
        append = TRUTHY(CAR(CDR(args)));
    int fd = lisp_plat_open(path, 1, append);
    if (fd < 0)
        lisp_file_error("open-output-file: cannot open %s", path);
    return make_port(PORT_FILE_OUT, fd);
}

static value prim_close_port(value args)
{
    port_close(check_port(CAR(args), "close-port"));
    return S_VOID;
}

static value prim_port_p(value args)
{
    value v = CAR(args);
    return (IS_PTR(v) && VTYPE(v) == T_PORT) ? S_TRUE : S_FALSE;
}

static value prim_input_port_p(value args)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_PORT)
        return S_FALSE;
    int k = (int)PORT_KIND(v);
    return (k == PORT_CONSOLE_IN || k == PORT_FILE_IN ||
            k == PORT_STRING_IN || k == PORT_BV_IN)
        ? S_TRUE : S_FALSE;
}

static value prim_output_port_p(value args)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_PORT)
        return S_FALSE;
    int k = (int)PORT_KIND(v);
    return (k == PORT_CONSOLE_OUT || k == PORT_FILE_OUT ||
            k == PORT_STRING_OUT || k == PORT_BV_OUT)
        ? S_TRUE : S_FALSE;
}

static value prim_eof_object(value args)
{
    (void)args;
    return S_EOF;
}

static value prim_eof_object_p(value args)
{
    return CAR(args) == S_EOF ? S_TRUE : S_FALSE;
}

static value prim_read(value args)
{
    value port = opt_port(args, 0, L.cur_in);
    return lisp_read(check_port(port, "read"));
}

static value prim_read_char(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_in), "read-char");
    int c = port_read_char(port);
    return c < 0 ? S_EOF : CHAR(c);
}

static value prim_peek_char(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_in), "peek-char");
    int c = port_peek_char(port);
    return c < 0 ? S_EOF : CHAR(c);
}

static value prim_read_line(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_in), "read-line");
    char buf[128];
    size_t n = 0;
    int c = port_read_char(port);
    if (c < 0)
        return S_EOF;
    while (c >= 0 && c != '\n') {
        if (c != '\r') {
            if (n < sizeof(buf) - 1)
                buf[n++] = (char)c;
        }
        c = port_read_char(port);
    }
    return make_string(buf, n);
}

static value prim_write(value args)
{
    value port = check_port(opt_port(args, 1, L.cur_out), "write");
    lisp_write(CAR(args), port, 0);
    return S_VOID;
}

static value prim_display(value args)
{
    value port = check_port(opt_port(args, 1, L.cur_out), "display");
    lisp_write(CAR(args), port, 1);
    return S_VOID;
}

static value prim_newline(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_out), "newline");
    port_write_char(port, '\n');
    return S_VOID;
}

static value prim_write_char(value args)
{
    value ch = CAR(args);
    if (!IS_CHAR(ch))
        lisp_error("write-char: expected a character");
    value port = check_port(opt_port(args, 1, L.cur_out), "write-char");
    port_write_char(port, CHAR_VAL(ch));
    return S_VOID;
}

static value prim_write_string(value args)
{
    value str = CAR(args);
    if (!IS_PTR(str) || VTYPE(str) != T_STRING)
        lisp_error("write-string: expected a string");
    value port = check_port(opt_port(args, 1, L.cur_out), "write-string");
    port_write_bytes(port, STR_BYTES(str), STR_LEN(str));
    return S_VOID;
}

static value prim_flush(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_out), "flush-output-port");
    port_flush(port);
    return S_VOID;
}

static value prim_char_ready_p(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_in), "char-ready?");
    int k = (int)PORT_KIND(port);
    if (k == PORT_STRING_IN || k == PORT_BV_IN)
        return (uint32_t)PORT_POS(port) < (uint32_t)PORT_LEN(port)
            ? S_TRUE : S_FALSE;
    if (k == PORT_CONSOLE_IN)
        return lisp_plat_console_pending() > 0 ? S_TRUE : S_FALSE;
    return S_FALSE;
}

static value prim_port_open_p(value args)
{
    value p = check_port(CAR(args), "port-open?");
    return TRUTHY(PORT_OPEN(p)) ? S_TRUE : S_FALSE;
}

static value prim_textual_port_p(value args)
{
    value p = check_port(CAR(args), "textual-port?");
    int k = (int)PORT_KIND(p);
    return (k == PORT_BV_IN || k == PORT_BV_OUT) ? S_FALSE : S_TRUE;
}

static value prim_binary_port_p(value args)
{
    value p = check_port(CAR(args), "binary-port?");
    int k = (int)PORT_KIND(p);
    return (k == PORT_BV_IN || k == PORT_BV_OUT) ? S_TRUE : S_FALSE;
}

static value prim_read_string(value args)
{
    int k = need_index(ARG(0), "read-string");
    value port = check_port(opt_port(args, 1, L.cur_in), "read-string");
    if (k == 0)
        return make_string("", 0);
    value bv = make_bytevector((uint32_t)k);
    int n = 0;
    for (; n < k; n++) {
        int c = port_read_char(port);
        if (c < 0)
            break;
        BV_BYTES(bv)[n] = (uint8_t)c;
    }
    if (n == 0)
        return S_EOF;
    return make_string((const char *)BV_BYTES(bv), (size_t)n);
}

static value prim_read_u8(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_in), "read-u8");
    int c = port_read_char(port);
    return c < 0 ? S_EOF : FIXNUM(c);
}

static value prim_peek_u8(value args)
{
    value port = check_port(opt_port(args, 0, L.cur_in), "peek-u8");
    int c = port_peek_char(port);
    return c < 0 ? S_EOF : FIXNUM(c);
}

static value prim_write_u8(value args)
{
    int c = need_index(ARG(0), "write-u8");
    value port = check_port(opt_port(args, 1, L.cur_out), "write-u8");
    port_write_char(port, c & 0xFF);
    return S_VOID;
}

static value prim_read_bytevector(value args)
{
    int k = need_index(ARG(0), "read-bytevector");
    value port = check_port(opt_port(args, 1, L.cur_in), "read-bytevector");
    if (k == 0)
        return make_bytevector(0);
    value bv = make_bytevector((uint32_t)k);
    int n = 0;
    for (; n < k; n++) {
        int c = port_read_char(port);
        if (c < 0)
            break;
        BV_BYTES(bv)[n] = (uint8_t)c;
    }
    if (n == 0)
        return S_EOF;
    if ((uint32_t)n == BV_LEN(bv))
        return bv;
    value out = make_bytevector((uint32_t)n);
    memcpy(BV_BYTES(out), BV_BYTES(bv), (size_t)n);
    return out;
}

static value prim_write_bytevector(value args)
{
    value bv = need_bytevector(ARG(0), "write-bytevector");
    value port = check_port(opt_port(args, 1, L.cur_out), "write-bytevector");
    port_write_bytes(port, BV_BYTES(bv), BV_LEN(bv));
    return S_VOID;
}

static value prim_open_input_bytevector(value args)
{
    value bv = need_bytevector(ARG(0), "open-input-bytevector");
    value p = make_port(PORT_BV_IN, -1);
    value copy = make_bytevector(BV_LEN(bv));
    if (BV_LEN(bv))
        memcpy(BV_BYTES(copy), BV_BYTES(bv), BV_LEN(bv));
    PORT_BUF(p) = copy;
    PORT_LEN(p) = (value)BV_LEN(bv);
    return p;
}

static value prim_open_output_bytevector(value args)
{
    (void)args;
    return make_port(PORT_BV_OUT, -1);
}

static value prim_get_output_bytevector(value args)
{
    value p = check_port(CAR(args), "get-output-bytevector");
    if ((int)PORT_KIND(p) != PORT_BV_OUT)
        lisp_error("get-output-bytevector: expected a bytevector output port");
    value bv = make_bytevector((uint32_t)PORT_LEN(p));
    if (PORT_LEN(p))
        memcpy(BV_BYTES(bv), BV_BYTES(PORT_BUF(p)), (size_t)PORT_LEN(p));
    return bv;
}

static value prim_set_current_input(value args)
{
    value old = L.cur_in;
    L.cur_in = check_port(CAR(args), "set-current-input-port!");
    return old;
}

static value prim_set_current_output(value args)
{
    value old = L.cur_out;
    L.cur_out = check_port(CAR(args), "set-current-output-port!");
    return old;
}

static value prim_set_current_error(value args)
{
    value old = L.cur_err;
    L.cur_err = check_port(CAR(args), "set-current-error-port!");
    return old;
}

static value prim_open_input_string(value args)
{
    value s = CAR(args);
    if (!IS_PTR(s) || VTYPE(s) != T_STRING)
        lisp_error("open-input-string: expected a string");
    return make_string_input_port(STR_BYTES(s), STR_LEN(s));
}

static value prim_open_output_string(value args)
{
    (void)args;
    return make_string_output_port();
}

static value prim_get_output_string(value args)
{
    value p = check_port(CAR(args), "get-output-string");
    if ((int)PORT_KIND(p) != PORT_STRING_OUT)
        lisp_error("get-output-string: expected a string output port");
    return make_string((const char *)BV_BYTES(PORT_BUF(p)),
                       (size_t)PORT_LEN(p));
}

static value prim_file_exists(value args)
{
    char path[256];
    path_arg(CAR(args), path, sizeof(path), "file-exists?");
    int fd = lisp_plat_open(path, 0, 0);
    if (fd < 0)
        return S_FALSE;
    lisp_plat_close(fd);
    return S_TRUE;
}

static value prim_delete_file(value args)
{
    char path[256];
    path_arg(CAR(args), path, sizeof(path), "delete-file");
    if (lisp_plat_unlink(path) != 0)
        lisp_file_error("delete-file: cannot delete %s", path);
    return S_VOID;
}

static value prim_rename_file(value args)
{
    char from[256], to[256];
    path_arg(CAR(args), from, sizeof(from), "rename-file");
    path_arg(CAR(CDR(args)), to, sizeof(to), "rename-file");
    if (lisp_plat_rename(from, to) != 0)
        lisp_file_error("rename-file: cannot rename %s", from);
    return S_VOID;
}

static value prim_file_size(value args)
{
    char path[256];
    path_arg(CAR(args), path, sizeof(path), "file-size");
    int fd = lisp_plat_open(path, 0, 0);
    if (fd < 0)
        lisp_file_error("file-size: cannot open %s", path);
    long size = lisp_plat_size(fd);
    lisp_plat_close(fd);
    return make_integer(size);
}

struct list_ctx {
    value head;
    value tail;
};

static void list_cb(const char *name, uint32_t size, void *ud)
{
    struct list_ctx *ctx = (struct list_ctx *)ud;
    value entry = cons(make_string_cstr(name), make_integer((int64_t)size));
    value cell = cons(entry, S_NIL);
    if (ctx->tail == S_NIL)
        ctx->head = cell;
    else
        SET_CDR(ctx->tail, cell);
    ctx->tail = cell;
}

static value prim_list_directory(value args)
{
    char path[256] = "/";
    if (args != S_NIL)
        path_arg(CAR(args), path, sizeof(path), "list-directory");
    struct list_ctx ctx;
    ctx.head = S_NIL;
    ctx.tail = S_NIL;
    lisp_plat_list(path, list_cb, &ctx);
    return ctx.head;
}

static const LispPrim port_prims[] LISP_FLASH = {
    { "current-input-port", prim_current_input, 0, 0 },
    { "current-output-port", prim_current_output, 0, 0 },
    { "current-error-port", prim_current_error, 0, 0 },
    { "open-input-file", prim_open_input_file, 1, 1 },
    { "open-output-file", prim_open_output_file, 1, 2 },
    { "close-port", prim_close_port, 1, 1 },
    { "close-input-port", prim_close_port, 1, 1 },
    { "close-output-port", prim_close_port, 1, 1 },
    { "port?", prim_port_p, 1, 1 },
    { "input-port?", prim_input_port_p, 1, 1 },
    { "output-port?", prim_output_port_p, 1, 1 },
    { "eof-object", prim_eof_object, 0, 0 },
    { "eof-object?", prim_eof_object_p, 1, 1 },
    { "read", prim_read, 0, 1 },
    { "read-char", prim_read_char, 0, 1 },
    { "peek-char", prim_peek_char, 0, 1 },
    { "read-line", prim_read_line, 0, 1 },
    { "write", prim_write, 1, 2 },
    { "display", prim_display, 1, 2 },
    { "newline", prim_newline, 0, 1 },
    { "write-char", prim_write_char, 1, 2 },
    { "write-string", prim_write_string, 1, 2 },
    { "flush-output-port", prim_flush, 0, 1 },
    { "char-ready?", prim_char_ready_p, 0, 1 },
    { "open-input-string", prim_open_input_string, 1, 1 },
    { "open-output-string", prim_open_output_string, 0, 0 },
    { "get-output-string", prim_get_output_string, 1, 1 },
    { "file-exists?", prim_file_exists, 1, 1 },
    { "delete-file", prim_delete_file, 1, 1 },
    { "rename-file", prim_rename_file, 2, 2 },
    { "file-size", prim_file_size, 1, 1 },
    { "list-directory", prim_list_directory, 0, 1 },
    { "port-open?", prim_port_open_p, 1, 1 },
    { "textual-port?", prim_textual_port_p, 1, 1 },
    { "binary-port?", prim_binary_port_p, 1, 1 },
    { "read-string", prim_read_string, 1, 2 },
    { "read-u8", prim_read_u8, 0, 1 },
    { "peek-u8", prim_peek_u8, 0, 1 },
    { "write-u8", prim_write_u8, 1, 2 },
    { "read-bytevector", prim_read_bytevector, 1, 2 },
    { "write-bytevector", prim_write_bytevector, 1, 2 },
    { "open-input-bytevector", prim_open_input_bytevector, 1, 1 },
    { "open-output-bytevector", prim_open_output_bytevector, 0, 0 },
    { "get-output-bytevector", prim_get_output_bytevector, 1, 1 },
    { "set-current-input-port!", prim_set_current_input, 1, 1 },
    { "set-current-output-port!", prim_set_current_output, 1, 1 },
    { "set-current-error-port!", prim_set_current_error, 1, 1 },
};

void lisp_port_init(void)
{
    lisp_define_prims(port_prims, sizeof(port_prims) / sizeof(port_prims[0]));
}
