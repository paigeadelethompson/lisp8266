/*
 * eval.c - evaluator, special forms, macro expansion, errors,
 *          continuations and the control-flow primitives.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lisp/lisp.h"

/* ------------------------------------------------------------------ */
/* Errors                                                             */
/* ------------------------------------------------------------------ */

void lisp_error(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    lisp_raise(make_error(make_string_cstr(buf), S_NIL));
}

static void error_kind(const char *kind, const char *fmt, va_list ap)
    __attribute__((noreturn));

static void error_kind(const char *kind, const char *fmt, va_list ap)
{
    char buf[160];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    value msg = make_string_cstr(buf);
    value k = lisp_intern(kind);
    lisp_raise(make_error_kind(msg, S_NIL, k));
}

void lisp_read_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    error_kind("read", fmt, ap);
}

void lisp_file_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    error_kind("file", fmt, ap);
}

static void unwind_winders(value target)
{
    while (L.winders != target) {
        if (L.winders == S_NIL)
            break; /* target not an ancestor; give up safely */
        value w = CAR(L.winders);
        L.winders = CDR(L.winders);
        value after = CDR(w);
        if (after != S_FALSE)
            lisp_apply(after, S_NIL);
    }
}

static void print_location(value loc, value port)
{
    if (!IS_PTR(loc) || VTYPE(loc) != T_LOC)
        return;
    value f = LOC_FILE(loc);
    if (IS_PTR(f) && VTYPE(f) == T_STRING)
        port_write_bytes(port, STR_BYTES(f), STR_LEN(f));
    else
        port_write_bytes(port, "<unknown>", 9);
    char buf[32];
    int n = snprintf(buf, sizeof(buf), ":%d:%d", LOC_LINE(loc), LOC_COL(loc));
    port_write_bytes(port, buf, (size_t)n);
}

static void print_procedure(value proc, value port)
{
    if (IS_PTR(proc) && VTYPE(proc) == T_CLOSURE) {
        value name = CLO_NAME(proc);
        if (IS_PTR(name) && VTYPE(name) == T_SYMBOL)
            lisp_write(name, port, 1);
        else
            port_write_bytes(port, "#<procedure>", 13);
        value loc = CLO_LOC(proc);
        if (IS_PTR(loc) && VTYPE(loc) == T_LOC) {
            port_write_bytes(port, " at ", 4);
            print_location(loc, port);
        }
    } else if (IS_PTR(proc) && VTYPE(proc) == T_PRIMITIVE) {
        const LispPrim *d = PRIM_DEF(proc);
        port_write_bytes(port, d->name, strlen(d->name));
    } else {
        port_write_bytes(port, "?", 1);
    }
}

void lisp_print_error(value err, value port)
{
    port_write_bytes(port, "Error: ", 7);
    if (IS_PTR(err) && VTYPE(err) == T_ERROR)
        lisp_write(ERR_MSG(err), port, 1);
    else
        lisp_write(err, port, 0);
    port_write_char(port, '\n');

    if (!IS_PTR(err) || VTYPE(err) != T_ERROR)
        return;

    value loc = ERR_LOC(err);
    if (IS_PTR(loc) && VTYPE(loc) == T_LOC) {
        port_write_bytes(port, "  at ", 5);
        print_location(loc, port);
        port_write_char(port, '\n');
    }
    value bt = ERR_BT(err);
    int n = 0;
    if (bt != S_FALSE)
        for (value p = bt; p != S_NIL && n < 10; p = CDR(p), n++) {
            port_write_bytes(port, "  in ", 5);
            print_procedure(CAR(p), port);
            port_write_char(port, '\n');
        }
}
/* ------------------------------------------------------------------ */
/* Environments                                                       */
/* ------------------------------------------------------------------ */

value lisp_env_new(value parent, int count)
{
    value e = lisp_alloc(T_ENV, (uint32_t)(2 + 2 * count));
    ENV_PARENT(e) = parent;
    VPAY(e)[1] = (value)count;
    return e;
}

static int env_find(value sym, value env, value *owner)
{
    for (; env != S_NIL; env = ENV_PARENT(env)) {
        uint32_t n = ENV_COUNT(env);
        for (uint32_t i = 0; i < n; i++) {
            if (ENV_SYM(env, i) == sym) {
                *owner = env;
                return (int)i;
            }
        }
    }
    return -1;
}

/* Resolve an identifier for macro/keyword lookup: aliases introduced by
 * syntax-rules carry their definition environment. */
static value resolve_binding(value sym)
{
    for (int i = 0; i < 16; i++) {
        value g = SYM_GLOBAL(sym);
        if (!IS_PTR(g) || VTYPE(g) != T_ALIAS)
            return g;
        value target = ALIAS_TARGET(g);
        value owner;
        int idx = env_find(target, ALIAS_ENV(g), &owner);
        if (idx >= 0)
            return ENV_VAL(owner, idx);
        sym = target;
    }
    return S_UNBOUND;
}

static void sym_to_cbuf(value sym, char *buf, size_t n)
{
    size_t len = SYM_NAME_LEN(sym);
    if (len >= n)
        len = n - 1;
    memcpy(buf, SYM_NAME(sym), len);
    buf[len] = '\0';
}

value lisp_env_lookup(value sym, value env)
{
    value owner;
    for (int i = 0; i < 16; i++) {
        int idx = env_find(sym, env, &owner);
        if (idx >= 0)
            return ENV_VAL(owner, idx);
        value g = SYM_GLOBAL(sym);
        if (IS_PTR(g) && VTYPE(g) == T_ALIAS) {
            /* definition-site meaning: continue in the alias's env */
            sym = ALIAS_TARGET(g);
            env = ALIAS_ENV(g);
            continue;
        }
        if (g == S_UNBOUND) {
            char name[48];
            sym_to_cbuf(sym, name, sizeof(name));
            lisp_error("unbound variable: %s", name);
        }
        return g;
    }
    lisp_error("unbound variable (alias cycle)");
}

void lisp_env_define(value env, value sym, value val)
{
    value owner;
    int i = env_find(sym, env, &owner);
    if (i >= 0) {
        ENV_VAL(owner, i) = val;
        return;
    }
    SYM_GLOBAL(sym) = val;
}

void lisp_env_set(value sym, value val, value env)
{
    value owner;
    for (int i = 0; i < 16; i++) {
        int idx = env_find(sym, env, &owner);
        if (idx >= 0) {
            ENV_VAL(owner, idx) = val;
            return;
        }
        value g = SYM_GLOBAL(sym);
        if (IS_PTR(g) && VTYPE(g) == T_ALIAS) {
            sym = ALIAS_TARGET(g);
            env = ALIAS_ENV(g);
            continue;
        }
        if (g == S_UNBOUND) {
            char name[48];
            sym_to_cbuf(sym, name, sizeof(name));
            lisp_error("set!: unbound variable: %s", name);
        }
        SYM_GLOBAL(sym) = val;
        return;
    }
    lisp_error("set!: unbound variable (alias cycle)");
}

/* ------------------------------------------------------------------ */
/* Small list helpers                                                 */
/* ------------------------------------------------------------------ */

static int is_pair(value v)
{
    return IS_PTR(v) && VTYPE(v) == T_PAIR;
}

static value list1(value a) { return cons(a, S_NIL); }
static value list2(value a, value b) { return cons(a, cons(b, S_NIL)); }
static value list3(value a, value b, value c) { return cons(a, cons(b, cons(c, S_NIL))); }
static value list4(value a, value b, value c, value d) { return cons(a, cons(b, cons(c, cons(d, S_NIL)))); }

static value reverse_list(value l)
{
    value r = S_NIL;
    while (l != S_NIL) {
        r = cons(CAR(l), r);
        l = CDR(l);
    }
    return r;
}

static value append2(value a, value b)
{
    if (a == S_NIL)
        return b;
    value head = S_NIL, tail = S_NIL;
    for (; a != S_NIL; a = CDR(a)) {
        value cell = cons(CAR(a), S_NIL);
        if (tail == S_NIL) head = cell; else SET_CDR(tail, cell);
        tail = cell;
    }
    SET_CDR(tail, b);
    return head;
}

static value gensym(void)
{
    return lisp_gensym("%g");
}

/* Quoted data is data, not code: hygiene aliases denote their original
 * identifier.  Rewrites in place (the datum is program-owned structure). */
static value strip_aliases(value v)
{
    if (IS_PTR(v) && VTYPE(v) == T_SYMBOL) {
        value g = SYM_GLOBAL(v);
        return (IS_PTR(g) && VTYPE(g) == T_ALIAS) ? lisp_resolve_id(v) : v;
    }
    if (is_pair(v)) {
        SET_CAR(v, strip_aliases(CAR(v)));
        SET_CDR(v, strip_aliases(CDR(v)));
        return v;
    }
    if (IS_PTR(v) && VTYPE(v) == T_VECTOR) {
        for (uint32_t i = 0; i < VEC_LEN(v); i++)
            VEC_SET(v, i, strip_aliases(VEC_REF(v, i)));
    }
    return v;
}

/* ------------------------------------------------------------------ */
/* Macro expansion of derived forms                                   */
/* ------------------------------------------------------------------ */

static value expand_once(value expr);
static value expand_quasiquote(value x, int depth);

static value expand_let(value expr)
{
    value second = CAR(CDR(expr));
    if (IS_PTR(second) && VTYPE(second) == T_SYMBOL) {
        /* named let */
        value name = second;
        value bindings = CAR(CDR(CDR(expr)));
        value body = CDR(CDR(CDR(expr)));
        value params = S_NIL, vals = S_NIL;
        for (value b = bindings; b != S_NIL; b = CDR(b)) {
            params = cons(CAR(CAR(b)), params);
            vals = cons(CAR(CDR(CAR(b))), vals);
        }
        params = reverse_list(params);
        vals = reverse_list(vals);
        value lam = cons(S_LAMBDA, cons(params, body));
        value set = list3(S_SET, name, lam);
        value call = cons(name, vals);
        value inner = cons(S_BEGIN, list2(set, call));
        value outer = cons(S_LAMBDA, cons(list1(name), list1(inner)));
        return cons(outer, list1(S_FALSE));
    }
    /* plain let */
    value bindings = second;
    value body = CDR(CDR(expr));
    value params = S_NIL, vals = S_NIL;
    for (value b = bindings; b != S_NIL; b = CDR(b)) {
        params = cons(CAR(CAR(b)), params);
        vals = cons(CAR(CDR(CAR(b))), vals);
    }
    params = reverse_list(params);
    vals = reverse_list(vals);
    return cons(cons(S_LAMBDA, cons(params, body)), vals);
}

static value expand_letstar(value expr)
{
    value bindings = CAR(CDR(expr));
    value body = CDR(CDR(expr));
    value result = cons(S_LET, cons(S_NIL, body));
    value rev = reverse_list(bindings);
    for (value b = rev; b != S_NIL; b = CDR(b))
        result = list3(S_LET, list1(CAR(b)), result);
    return result;
}

static value expand_letrec(value expr)
{
    value bindings = CAR(CDR(expr));
    value body = CDR(CDR(expr));
    value params = S_NIL, inits = S_NIL;
    for (value b = bindings; b != S_NIL; b = CDR(b)) {
        params = cons(CAR(CAR(b)), params);
        inits = cons(CAR(CDR(CAR(b))), inits);
    }
    params = reverse_list(params);
    inits = reverse_list(inits);

    value forms = S_NIL;
    value p = params, i = inits;
    while (p != S_NIL) {
        forms = cons(list3(S_SET, CAR(p), CAR(i)), forms);
        p = CDR(p);
        i = CDR(i);
    }
    forms = reverse_list(forms);
    forms = append2(forms, body);
    value seq = cons(S_BEGIN, forms);
    value lam = cons(S_LAMBDA, cons(params, list1(seq)));
    value vals = S_NIL;
    for (value b = bindings; b != S_NIL; b = CDR(b))
        vals = cons(S_FALSE, vals);
    return cons(lam, vals);
}

static value expand_cond(value expr)
{
    value clauses = CDR(expr);
    if (clauses == S_NIL)
        return cons(S_BEGIN, S_NIL);
    value clause = CAR(clauses);
    value rest = expand_cond(cons(S_COND, CDR(clauses)));
    if (lisp_resolve_id(CAR(clause)) == S_ELSE)
        return cons(S_BEGIN, CDR(clause));
    value test = CAR(clause);
    value body = CDR(clause);
    if (body == S_NIL)
        return list3(S_OR, test, rest);
    if (lisp_resolve_id(CAR(body)) == S_ARROW) {
        value tmp = gensym();
        value f = CAR(CDR(body));
        return list3(S_LET, list1(list2(tmp, test)),
                     list4(S_IF, tmp, list2(f, tmp), rest));
    }
    return list4(S_IF, test, cons(S_BEGIN, body), rest);
}

static value expand_case(value expr)
{
    value key = CAR(CDR(expr));
    value clauses = CDR(CDR(expr));
    value tmp = gensym();
    value cond_clauses = S_NIL, tail = S_NIL;
    for (value c = clauses; c != S_NIL; c = CDR(c)) {
        value clause = CAR(c);
        value datums = CAR(clause);
        value body = CDR(clause);
        value nc;
        if (lisp_resolve_id(datums) == S_ELSE)
            nc = cons(S_ELSE, body);
        else
            nc = cons(list3(lisp_intern("memv"), tmp,
                             list2(S_QUOTE, datums)), body);
        value cell = cons(nc, S_NIL);
        if (tail == S_NIL) cond_clauses = cell; else SET_CDR(tail, cell);
        tail = cell;
    }
    return list3(S_LET, list1(list2(tmp, key)), cons(S_COND, cond_clauses));
}

static value expand_and(value expr)
{
    value rest = CDR(expr);
    if (rest == S_NIL)
        return S_TRUE;
    if (CDR(rest) == S_NIL)
        return CAR(rest);
    return list4(S_IF, CAR(rest), cons(S_AND, CDR(rest)), S_FALSE);
}

static value expand_or(value expr)
{
    value rest = CDR(expr);
    if (rest == S_NIL)
        return S_FALSE;
    if (CDR(rest) == S_NIL)
        return CAR(rest);
    value tmp = gensym();
    return list3(S_LET, list1(list2(tmp, CAR(rest))),
                 list4(S_IF, tmp, tmp, cons(S_OR, CDR(rest))));
}

static value expand_when(value expr)
{
    value test = CAR(CDR(expr));
    value body = CDR(CDR(expr));
    return list4(S_IF, test, cons(S_BEGIN, body), cons(S_BEGIN, S_NIL));
}

static value expand_unless(value expr)
{
    value test = CAR(CDR(expr));
    value body = CDR(CDR(expr));
    return list4(S_IF, test, cons(S_BEGIN, S_NIL), cons(S_BEGIN, body));
}

static value expand_do(value expr)
{
    value bindings = CAR(CDR(expr));
    value test_clause = CAR(CDR(CDR(expr)));
    value commands = CDR(CDR(CDR(expr)));
    value test = CAR(test_clause);
    value results = CDR(test_clause);

    value loop = gensym();
    value named_bindings = S_NIL;
    value step_args = S_NIL;

    for (value b = bindings; b != S_NIL; b = CDR(b)) {
        value binding = CAR(b);
        value var = CAR(binding);
        value init = CAR(CDR(binding));
        value step = CDR(CDR(binding)) != S_NIL ? CAR(CDR(CDR(binding))) : var;
        named_bindings = cons(list2(var, init), named_bindings);
        step_args = cons(step, step_args);
    }
    named_bindings = reverse_list(named_bindings);
    step_args = reverse_list(step_args);

    value recur = cons(loop, step_args);
    value else_body = cons(S_BEGIN, append2(commands, list1(recur)));
    value if_expr = list4(S_IF, test, cons(S_BEGIN, results), else_body);
    return cons(S_LET, cons(loop, cons(named_bindings, list1(if_expr))));
}

static value expand_quasiquote(value x, int depth)
{
    if (is_pair(x)) {
        value h = CAR(x);
        if (lisp_resolve_id(h) == S_UNQUOTE) {
            if (depth == 1)
                return CAR(CDR(x));
            return list3(lisp_intern("list"), list2(S_QUOTE, S_UNQUOTE),
                         expand_quasiquote(CAR(CDR(x)), depth - 1));
        }
        if (lisp_resolve_id(h) == S_QQ) {
            return list3(lisp_intern("list"), list2(S_QUOTE, S_QQ),
                         expand_quasiquote(CAR(CDR(x)), depth + 1));
        }
        if (is_pair(h) && lisp_resolve_id(CAR(h)) == S_UNQUOTE_SPLICING) {
            if (depth == 1) {
                return list3(lisp_intern("append"), CAR(CDR(h)),
                             expand_quasiquote(CDR(x), depth));
            }
            value inner = list3(lisp_intern("list"),
                                list2(S_QUOTE, S_UNQUOTE_SPLICING),
                                expand_quasiquote(CAR(CDR(h)), depth - 1));
            return list3(lisp_intern("cons"), inner,
                         expand_quasiquote(CDR(x), depth));
        }
        return list3(lisp_intern("cons"), expand_quasiquote(h, depth),
                     expand_quasiquote(CDR(x), depth));
    }
    if (IS_PTR(x) && VTYPE(x) == T_VECTOR) {
        uint32_t n = VEC_LEN(x);
        value lst = S_NIL;
        for (uint32_t i = n; i > 0; i--)
            lst = cons(VEC_REF(x, i - 1), lst);
        return list2(lisp_intern("list->vector"), expand_quasiquote(lst, depth));
    }
    return list2(S_QUOTE, x);
}

static value expand_include(value expr)
{
    value forms = S_NIL, tail = S_NIL;
    for (value files = CDR(expr); files != S_NIL; files = CDR(files)) {
        value pathv = CAR(files);
        if (!IS_PTR(pathv) || VTYPE(pathv) != T_STRING)
            lisp_error("include: expected a string path");
        char path[256];
        size_t len = STR_LEN(pathv);
        if (len >= sizeof(path))
            lisp_error("include: path too long");
        memcpy(path, STR_BYTES(pathv), len);
        path[len] = '\0';

        int fd = lisp_plat_open(path, 0, 0);
        if (fd < 0)
            lisp_file_error("include: cannot open %s", path);
        value port = make_port(PORT_FILE_IN, fd);
        for (;;) {
            value form = lisp_read(port);
            if (form == S_EOF)
                break;
            if (form == S_INCOMPLETE)
                lisp_read_error("include: unexpected end of file in %s", path);
            value cell = cons(form, S_NIL);
            if (tail == S_NIL)
                forms = cell;
            else
                SET_CDR(tail, cell);
            tail = cell;
        }
        port_close(port);
    }
    return cons(S_BEGIN, forms);
}

static value expand_once(value expr)
{
    value head = CAR(expr);
    if (!IS_PTR(head) || VTYPE(head) != T_SYMBOL)
        return expr;

    value g = resolve_binding(head);
    if (IS_PTR(g) && VTYPE(g) == T_MACRO)
        return lisp_apply(MACRO_CLOSURE(g), CDR(expr));
    if (IS_PTR(g) && VTYPE(g) == T_SYNTAX)
        return lisp_syntax_expand(g, expr);

    value kw = lisp_resolve_id(head);
    if (kw == S_LET) return expand_let(expr);
    if (kw == S_LETSTAR) return expand_letstar(expr);
    if (kw == S_LETREC) return expand_letrec(expr);
    if (kw == S_LETRECSTAR) return expand_letrec(expr);
    if (kw == S_COND) return expand_cond(expr);
    if (kw == S_CASE) return expand_case(expr);
    if (kw == S_AND) return expand_and(expr);
    if (kw == S_OR) return expand_or(expr);
    if (kw == S_WHEN) return expand_when(expr);
    if (kw == S_UNLESS) return expand_unless(expr);
    if (kw == S_DO) return expand_do(expr);
    if (kw == S_QQ) return expand_quasiquote(CAR(CDR(expr)), 1);
    if (kw == lisp_intern("include")) return expand_include(expr);
    return expr;
}

/* ------------------------------------------------------------------ */
/* The abstract machine                                                */
/* ------------------------------------------------------------------ */
/*
 * Evaluation uses an explicit continuation chain allocated on the Scheme
 * heap (a CEK-style machine), so a continuation is ordinary data that can be
 * captured, stored and entered again any number of times.  The machine
 * registers live in L so a blocked FreeRTOS task can save and restore them.
 *
 * A frame is a T_FRAME object laid out as [tag, next-frame, payload...].
 * Frames are never mutated after construction, which makes captured
 * continuations multi-shot.  Every chain ends in a FR_BOTTOM frame tagged
 * with the id of the run (C-level invocation) that owns it; a continuation
 * may only be re-entered while its run is still on the C stack.
 */

enum {
    M_EVAL = 0,
    M_APPLY,
    M_RETURN,
    M_DONE
};

enum {
    FR_BOTTOM = 0,
    FR_IF,           /* 0 consequent  1 alternate list  2 env */
    FR_SEQ,          /* 0 remaining body  1 env */
    FR_OP,           /* 0 args  1 env */
    FR_ARGS,         /* 0 proc  1 reversed args  2 remaining  3 env */
    FR_SET,          /* 0 name  1 env */
    FR_DEFINE,       /* 0 name  1 env */
    FR_DEFINE_MACRO, /* 0 name  1 env */
    FR_GUARD,        /* 0 clauses  1 var  2 env  3 winders */
    FR_DW_ENTER,     /* 0 winder  1 thunk */
    FR_DW_THUNK,     /* 0 winder */
    FR_DW_AFTER,     /* 0 result */
    FR_REWIND,       /* 0 leave  1 enter  2 target  3 value  4 action  5 cont */
    FR_CWV,          /* 0 consumer */
    FR_MAP,          /* 0 proc  1 cursors  2 reversed result  3 foreach? */
    FR_FORCE,        /* 0 promise */
    FR_LOAD,         /* 0 port  1 file name */
    FR_CALL          /* 0 procedure (backtrace marker; tail calls replace it) */
};

enum { ACT_RETURN = 0, ACT_RAISE };
enum { PENDING_NONE = 0, PENDING_RAISE, PENDING_CONT };

#define FRAME_TAG(v)  ((int)FIXNUM_VAL(VPAY(v)[0]))
#define FRAME_NEXT(v) VPAY(v)[1]
#define FRAME_X(v, i) VPAY(v)[2 + (i)]

typedef struct MachineRun {
    struct MachineRun *prev;
    int id;
    int eval_depth;
    jmp_buf jb;
    Machine suspended;      /* state of the enclosing run while this one runs */
} MachineRun;

#define CURRENT_RUN ((MachineRun *)L.run)

static value make_frame(int tag, value next, int fields)
{
    value f = lisp_alloc(T_FRAME, (uint32_t)(2 + fields));
    VPAY(f)[0] = FIXNUM(tag);
    VPAY(f)[1] = next;
    for (int i = 0; i < fields; i++)
        VPAY(f)[2 + i] = S_UNDEF;
    return f;
}

static void set_eval(value expr, value env)
{
    L.m.expr = expr;
    L.m.env = env;
    L.m.mode = M_EVAL;
}

static void set_apply(value proc, value args)
{
    L.m.proc = proc;
    L.m.args = args;
    L.m.mode = M_APPLY;
}

static void set_return(value v)
{
    L.m.val = v;
    L.m.mode = M_RETURN;
}

static int memq_list(value x, value list)
{
    for (; list != S_NIL; list = CDR(list))
        if (CAR(list) == x)
            return 1;
    return 0;
}

static value make_closure(value params, value body, value env)
{
    value c = lisp_alloc(T_CLOSURE, 5);
    CLO_PARAMS(c) = params;
    CLO_BODY(c) = body;
    CLO_ENV(c) = env;
    CLO_LOC(c) = L.current_loc;
    CLO_NAME(c) = S_FALSE;
    return c;
}

static value make_promise(value expr, value env)
{
    value p = lisp_alloc(T_PROMISE, 4);
    PROM_EXPR(p) = expr;
    PROM_ENV(p) = env;
    PROM_DONE(p) = S_FALSE;
    PROM_VAL(p) = S_UNDEF;
    return p;
}

static int is_define_form(value f)
{
    return is_pair(f) && CAR(f) == S_DEFINE;
}

/* Bind a closure's formals to the actual arguments in a new frame. */
static value bind_closure(value clo, value args)
{
    value params = CLO_PARAMS(clo);
    int n = 0;
    value p = params;
    while (is_pair(p)) {
        n++;
        p = CDR(p);
    }
    int rest = (p != S_NIL);
    int argc = lisp_list_length(args);
    if (argc < 0)
        lisp_error("procedure: improper argument list");
    if (!rest && argc != n)
        lisp_error("procedure: expected %d arguments, got %d", n, argc);
    if (rest && argc < n)
        lisp_error("procedure: expected at least %d arguments, got %d", n, argc);

    value env = lisp_env_new(CLO_ENV(clo), n + (rest ? 1 : 0));
    value a = args;
    for (int i = 0; i < n; i++) {
        ENV_SYM(env, i) = CAR(params);
        ENV_VAL(env, i) = CAR(a);
        params = CDR(params);
        a = CDR(a);
    }
    if (rest) {
        ENV_SYM(env, n) = params;
        ENV_VAL(env, n) = a;
    }
    return env;
}

/* Pre-scan leading internal definitions into a frame so they are in scope
 * for the whole body (letrec* semantics). */
static value prescan_defines(value body, value env)
{
    int count = 0;
    value p = body;
    while (is_pair(p) && is_define_form(CAR(p))) {
        count++;
        p = CDR(p);
    }
    if (!count)
        return env;

    value newenv = lisp_env_new(env, count);
    p = body;
    for (int i = 0; i < count; i++, p = CDR(p)) {
        value target = CAR(CDR(CAR(p)));
        value name = is_pair(target) ? CAR(target) : target;
        ENV_SYM(newenv, i) = name;
        ENV_VAL(newenv, i) = S_UNBOUND;
    }
    return newenv;
}

/* Evaluate a body: the first form now, the rest through FR_SEQ frames. */
static void start_body(value body, value env)
{
    if (body == S_NIL) {
        set_return(S_VOID);
        return;
    }
    if (CDR(body) != S_NIL) {
        value k = make_frame(FR_SEQ, L.m.kont, 2);
        FRAME_X(k, 0) = CDR(body);
        FRAME_X(k, 1) = env;
        L.m.kont = k;
    }
    set_eval(CAR(body), env);
}

static void continue_seq(value rest, value env)
{
    if (rest == S_NIL) {
        set_return(S_VOID);
        return;
    }
    if (CDR(rest) != S_NIL) {
        value k = make_frame(FR_SEQ, L.m.kont, 2);
        FRAME_X(k, 0) = CDR(rest);
        FRAME_X(k, 1) = env;
        L.m.kont = k;
    }
    set_eval(CAR(rest), env);
}

/* ------------------------------------------------------------------ */
/* Machine steps                                                       */
/* ------------------------------------------------------------------ */

static void machine_call_cc(value args);
static void machine_apply_prim(value args);
static void machine_dynamic_wind(value args);
static void machine_cwv(value args);
static void machine_map(value args, int foreach);
static void machine_force(value args);
static void machine_eval(value args);
static void machine_load(value args);
static void rewind_step(value f);
static void map_step(value proc, value cursors, value rev, int foreach);
static void load_step(value port, value fname, value last);
static void start_rewind(value target, value target_w, value val, int action,
                         value cont);

static value prim_apply(value args);
static value prim_call_cc(value args);
static value prim_dynamic_wind(value args);
static value prim_call_with_values(value args);
static value prim_map(value args);
static value prim_for_each(value args);
static value prim_force(value args);
static value prim_eval(value args);
static value prim_load(value args);

static void eval_define_step(value expr, value env)
{
    value target = CAR(CDR(expr));
    if (is_pair(target)) {
        value clo = make_closure(CDR(target), CDR(CDR(expr)), env);
        CLO_NAME(clo) = CAR(target);
        lisp_env_define(env, CAR(target), clo);
        set_return(S_VOID);
        return;
    }
    /* A definition is only allowed at the top level or in a body whose
     * leading definitions were pre-scanned into a frame (R7RS). */
    if (env != S_NIL) {
        value owner;
        if (env_find(target, env, &owner) < 0) {
            char buf[48];
            sym_to_cbuf(target, buf, sizeof(buf));
            lisp_error("definition in expression context: %s", buf);
        }
    }
    value rest = CDR(CDR(expr));
    if (rest == S_NIL) {
        lisp_env_define(env, target, S_VOID);
        set_return(S_VOID);
        return;
    }
    value k = make_frame(FR_DEFINE, L.m.kont, 2);
    FRAME_X(k, 0) = target;
    FRAME_X(k, 1) = env;
    L.m.kont = k;
    set_eval(CAR(rest), env);
}

static void eval_define_macro_step(value expr, value env)
{
    value target = CAR(CDR(expr));
    if (is_pair(target)) {
        value clo = make_closure(CDR(target), CDR(CDR(expr)), env);
        value m = lisp_alloc(T_MACRO, 1);
        MACRO_CLOSURE(m) = clo;
        lisp_env_define(env, CAR(target), m);
        set_return(S_VOID);
        return;
    }
    value k = make_frame(FR_DEFINE_MACRO, L.m.kont, 2);
    FRAME_X(k, 0) = target;
    FRAME_X(k, 1) = env;
    L.m.kont = k;
    set_eval(CAR(CDR(expr)), env);
}

static void eval_step(void)
{
    value expr = L.m.expr;
    value env = L.m.env;
    int expansions = 0;

    while (is_pair(expr)) {
        value expanded = expand_once(expr);
        if (expanded == expr)
            break;
        if (++expansions > 1000)
            lisp_error("macro expansion limit exceeded");
        expr = expanded;
    }

    if (!is_pair(expr)) {
        if (IS_PTR(expr) && VTYPE(expr) == T_SYMBOL)
            set_return(lisp_env_lookup(expr, env));
        else
            set_return(expr);
        return;
    }

    value head = CAR(expr);
    if (IS_PTR(head) && VTYPE(head) == T_SYMBOL) {
        value kw = lisp_resolve_id(head);
        if (kw == S_QUOTE) {
            set_return(strip_aliases(CAR(CDR(expr))));
            return;
        }
        if (kw == S_IF) {
            value k = make_frame(FR_IF, L.m.kont, 3);
            FRAME_X(k, 0) = CAR(CDR(CDR(expr)));
            FRAME_X(k, 1) = CDR(CDR(CDR(expr)));
            FRAME_X(k, 2) = env;
            L.m.kont = k;
            set_eval(CAR(CDR(expr)), env);
            return;
        }
        if (kw == S_LAMBDA) {
            set_return(make_closure(CAR(CDR(expr)), CDR(CDR(expr)), env));
            return;
        }
        if (kw == S_DEFINE) {
            eval_define_step(expr, env);
            return;
        }
        if (kw == S_SET) {
            value k = make_frame(FR_SET, L.m.kont, 2);
            FRAME_X(k, 0) = CAR(CDR(expr));
            FRAME_X(k, 1) = env;
            L.m.kont = k;
            set_eval(CAR(CDR(CDR(expr))), env);
            return;
        }
        if (kw == S_BEGIN) {
            start_body(CDR(expr), env);
            return;
        }
        if (kw == S_DEFINE_MACRO) {
            eval_define_macro_step(expr, env);
            return;
        }
        if (kw == S_DEFINE_SYNTAX) {
            value name = CAR(CDR(expr));
            value sx = lisp_make_syntax(CAR(CDR(CDR(expr))), env);
            lisp_env_define(env, name, sx);
            set_return(S_VOID);
            return;
        }
        if (kw == S_GUARD) {
            value spec = CAR(CDR(expr));
            value var = CAR(spec);
            value clauses = CDR(spec);
            value body = CDR(CDR(expr));

            /* Prepare everything the handler needs now, so raising an error
             * needs no allocation: the variable frame and the clause code
             * (expanded eagerly, as a macro would). */
            value clause_env = lisp_env_new(env, 1);
            ENV_SYM(clause_env, 0) = var;
            ENV_VAL(clause_env, 0) = S_UNDEF;
            value clause_expr = cons(S_COND, clauses);
            int guard_expansions = 0;
            for (;;) {
                value e = expand_once(clause_expr);
                if (e == clause_expr)
                    break;
                if (++guard_expansions > 1000)
                    lisp_error("macro expansion limit exceeded");
                clause_expr = e;
            }

            value k = make_frame(FR_GUARD, L.m.kont, 3);
            FRAME_X(k, 0) = clause_expr;
            FRAME_X(k, 1) = clause_env;
            FRAME_X(k, 2) = L.winders;
            L.m.kont = k;
            start_body(body, prescan_defines(body, env));
            return;
        }
        if (kw == S_DELAY) {
            set_return(make_promise(CAR(CDR(expr)), env));
            return;
        }
    }

    /* application */
    value k = make_frame(FR_OP, L.m.kont, 2);
    FRAME_X(k, 0) = CDR(expr);
    FRAME_X(k, 1) = env;
    L.m.kont = k;
    set_eval(head, env);
}

static void apply_step(void)
{
    value proc = L.m.proc;
    value args = L.m.args;

    if (!IS_PTR(proc))
        lisp_error("attempt to call a non-procedure");

    switch (VTYPE(proc)) {
    case T_PRIMITIVE: {
        const LispPrim *d = PRIM_DEF(proc);
        int argc = lisp_list_length(args);
        if (argc < 0)
            lisp_error("%s: improper argument list", d->name);
        if (argc < d->min_args || (d->max_args >= 0 && argc > d->max_args))
            lisp_error("%s: wrong number of arguments (%d)", d->name, argc);

        /* Procedures that manipulate the machine state directly. */
        if (d->fn == prim_call_cc) { machine_call_cc(args); return; }
        if (d->fn == prim_apply) { machine_apply_prim(args); return; }
        if (d->fn == prim_dynamic_wind) { machine_dynamic_wind(args); return; }
        if (d->fn == prim_call_with_values) { machine_cwv(args); return; }
        if (d->fn == prim_map) { machine_map(args, 0); return; }
        if (d->fn == prim_for_each) { machine_map(args, 1); return; }
        if (d->fn == prim_force) { machine_force(args); return; }
        if (d->fn == prim_eval) { machine_eval(args); return; }
        if (d->fn == prim_load) { machine_load(args); return; }

        set_return(d->fn(args));
        return;
    }
    case T_CLOSURE: {
        /* Backtrace marker.  A FR_CALL on top of the chain means this call is
         * in tail position, so it replaces the marker instead of growing. */
        if (L.m.kont != S_NIL && FRAME_TAG(L.m.kont) == FR_CALL)
            L.m.kont = make_frame(FR_CALL, FRAME_NEXT(L.m.kont), 1);
        else
            L.m.kont = make_frame(FR_CALL, L.m.kont, 1);
        FRAME_X(L.m.kont, 0) = proc;

        value env = bind_closure(proc, args);
        value body = CLO_BODY(proc);
        env = prescan_defines(body, env);
        start_body(body, env);
        return;
    }
    case T_CONTINUATION: {
        if (lisp_list_length(args) != 1)
            lisp_error("continuation: expected 1 argument");
        start_rewind(CONT_CHAIN(proc), CONT_WINDERS(proc), CAR(args),
                     ACT_RETURN, proc);
        return;
    }
    default:
        lisp_error("attempt to call a non-procedure");
    }
}

static void return_step(void)
{
    value val = L.m.val;
    value k = L.m.kont;

    switch (FRAME_TAG(k)) {
    case FR_BOTTOM:
        L.m.mode = M_DONE;
        return;

    case FR_IF: {
        L.m.kont = FRAME_NEXT(k);
        value env = FRAME_X(k, 2);
        if (TRUTHY(val)) {
            set_eval(FRAME_X(k, 0), env);
        } else {
            value alt = FRAME_X(k, 1);
            if (alt == S_NIL)
                set_return(S_VOID);
            else
                set_eval(CAR(alt), env);
        }
        return;
    }

    case FR_SEQ: {
        value rest = FRAME_X(k, 0);
        value env = FRAME_X(k, 1);
        L.m.kont = FRAME_NEXT(k);
        continue_seq(rest, env);
        return;
    }

    case FR_OP: {
        value args = FRAME_X(k, 0);
        value env = FRAME_X(k, 1);
        L.m.kont = FRAME_NEXT(k);
        if (args == S_NIL) {
            set_apply(val, S_NIL);
        } else {
            value nk = make_frame(FR_ARGS, L.m.kont, 4);
            FRAME_X(nk, 0) = val;
            FRAME_X(nk, 1) = S_NIL;
            FRAME_X(nk, 2) = args;
            FRAME_X(nk, 3) = env;
            L.m.kont = nk;
            set_eval(CAR(args), env);
        }
        return;
    }

    case FR_ARGS: {
        value proc = FRAME_X(k, 0);
        value got = cons(val, FRAME_X(k, 1));
        value rest = CDR(FRAME_X(k, 2));
        value env = FRAME_X(k, 3);
        L.m.kont = FRAME_NEXT(k);
        if (rest == S_NIL) {
            set_apply(proc, reverse_list(got));
        } else {
            value nk = make_frame(FR_ARGS, L.m.kont, 4);
            FRAME_X(nk, 0) = proc;
            FRAME_X(nk, 1) = got;
            FRAME_X(nk, 2) = rest;
            FRAME_X(nk, 3) = env;
            L.m.kont = nk;
            set_eval(CAR(rest), env);
        }
        return;
    }

    case FR_SET: {
        value name = FRAME_X(k, 0);
        value env = FRAME_X(k, 1);
        L.m.kont = FRAME_NEXT(k);
        lisp_env_set(name, val, env);
        set_return(S_VOID);
        return;
    }

    case FR_DEFINE: {
        value name = FRAME_X(k, 0);
        value env = FRAME_X(k, 1);
        L.m.kont = FRAME_NEXT(k);
        if (IS_PTR(val) && VTYPE(val) == T_CLOSURE && CLO_NAME(val) == S_FALSE &&
            IS_PTR(name) && VTYPE(name) == T_SYMBOL)
            CLO_NAME(val) = name;
        lisp_env_define(env, name, val);
        set_return(S_VOID);
        return;
    }

    case FR_DEFINE_MACRO: {
        value name = FRAME_X(k, 0);
        value env = FRAME_X(k, 1);
        L.m.kont = FRAME_NEXT(k);
        if (!IS_PTR(val) || VTYPE(val) != T_CLOSURE)
            lisp_error("define-macro: expected a procedure");
        value m = lisp_alloc(T_MACRO, 1);
        MACRO_CLOSURE(m) = val;
        lisp_env_define(env, name, m);
        set_return(S_VOID);
        return;
    }

    case FR_GUARD:
        L.m.kont = FRAME_NEXT(k);
        set_return(val);
        return;

    case FR_DW_ENTER: {
        value w = FRAME_X(k, 0);
        value thunk = FRAME_X(k, 1);
        L.winders = cons(w, L.winders);
        value nk = make_frame(FR_DW_THUNK, FRAME_NEXT(k), 1);
        FRAME_X(nk, 0) = w;
        L.m.kont = nk;
        set_apply(thunk, S_NIL);
        return;
    }

    case FR_DW_THUNK: {
        value w = FRAME_X(k, 0);
        L.winders = CDR(L.winders);
        value nk = make_frame(FR_DW_AFTER, FRAME_NEXT(k), 1);
        FRAME_X(nk, 0) = val;
        L.m.kont = nk;
        set_apply(CDR(w), S_NIL);
        return;
    }

    case FR_DW_AFTER:
        L.m.kont = FRAME_NEXT(k);
        set_return(FRAME_X(k, 0));
        return;

    case FR_REWIND:
        rewind_step(k);
        return;

    case FR_CALL:
        L.m.kont = FRAME_NEXT(k);
        set_return(val);
        return;

    case FR_CWV: {
        value consumer = FRAME_X(k, 0);
        L.m.kont = FRAME_NEXT(k);
        value arglist = S_NIL;
        if (IS_PTR(val) && VTYPE(val) == T_VALUES) {
            int n = (int)VALUES_COUNT(val);
            for (int i = n - 1; i >= 0; i--)
                arglist = cons(VALUES_REF(val, i), arglist);
        } else {
            arglist = cons(val, S_NIL);
        }
        set_apply(consumer, arglist);
        return;
    }

    case FR_MAP: {
        value proc = FRAME_X(k, 0);
        value cursors = FRAME_X(k, 1);
        value rev = FRAME_X(k, 2);
        int foreach = (int)FIXNUM_VAL(FRAME_X(k, 3));
        L.m.kont = FRAME_NEXT(k);
        if (!foreach)
            rev = cons(val, rev);
        map_step(proc, cursors, rev, foreach);
        return;
    }

    case FR_FORCE: {
        value p = FRAME_X(k, 0);
        L.m.kont = FRAME_NEXT(k);
        PROM_VAL(p) = val;
        PROM_DONE(p) = S_TRUE;
        set_return(val);
        return;
    }

    case FR_LOAD: {
        value port = FRAME_X(k, 0);
        value fname = FRAME_X(k, 1);
        L.m.kont = FRAME_NEXT(k);
        load_step(port, fname, val);
        return;
    }

    default:
        lisp_error("corrupt continuation");
    }
}

static void machine_loop(void)
{
    static uint32_t safe_counter;

    for (;;) {
        if ((++safe_counter & 0x3FFu) == 0) {
            if (lisp_plat_break_requested())
                lisp_error("interrupted");
            lisp_plat_idle();
        }
        switch (L.m.mode) {
        case M_EVAL:
            eval_step();
            break;
        case M_APPLY:
            apply_step();
            break;
        case M_RETURN:
            return_step();
            break;
        default:
            return;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Machine-native primitives                                           */
/* ------------------------------------------------------------------ */

static void machine_call_cc(value args)
{
    value proc = CAR(args);
    value k = lisp_alloc(T_CONTINUATION, 3);
    CONT_CHAIN(k) = L.m.kont;
    CONT_WINDERS(k) = L.winders;
    VPAY(k)[2] = (value)(CURRENT_RUN ? CURRENT_RUN->id : 0);
    set_apply(proc, cons(k, S_NIL));
}

static void machine_apply_prim(value args)
{
    value proc = CAR(args);
    value rest = CDR(args);
    if (rest == S_NIL)
        lisp_error("apply: expected at least one argument list");

    value head = S_NIL, tail = S_NIL;
    value p = rest;
    while (CDR(p) != S_NIL) {
        value cell = cons(CAR(p), S_NIL);
        if (tail == S_NIL) head = cell; else SET_CDR(tail, cell);
        tail = cell;
        p = CDR(p);
    }
    value last = CAR(p);
    if (lisp_list_length(last) < 0)
        lisp_error("apply: last argument must be a proper list");
    set_apply(proc, append2(head, last));
}

static void machine_dynamic_wind(value args)
{
    value before = CAR(args);
    value thunk = CAR(CDR(args));
    value after = CAR(CDR(CDR(args)));
    value w = cons(before, after);
    value k = make_frame(FR_DW_ENTER, L.m.kont, 2);
    FRAME_X(k, 0) = w;
    FRAME_X(k, 1) = thunk;
    L.m.kont = k;
    set_apply(before, S_NIL);
}

static void machine_cwv(value args)
{
    value producer = CAR(args);
    value consumer = CAR(CDR(args));
    value k = make_frame(FR_CWV, L.m.kont, 1);
    FRAME_X(k, 0) = consumer;
    L.m.kont = k;
    set_apply(producer, S_NIL);
}

static void map_step(value proc, value cursors, value rev, int foreach)
{
    value arglist = S_NIL, atail = S_NIL;
    value next = S_NIL, ntail = S_NIL;

    for (value c = cursors; c != S_NIL; c = CDR(c)) {
        value cur = CAR(c);
        if (cur == S_NIL) {
            set_return(foreach ? S_VOID : reverse_list(rev));
            return;
        }
        if (!is_pair(cur))
            lisp_error("%s: expected proper lists", foreach ? "for-each" : "map");
        value a = cons(CAR(cur), S_NIL);
        if (atail == S_NIL) arglist = a; else SET_CDR(atail, a);
        atail = a;
        value n = cons(CDR(cur), S_NIL);
        if (ntail == S_NIL) next = n; else SET_CDR(ntail, n);
        ntail = n;
    }

    value k = make_frame(FR_MAP, L.m.kont, 4);
    FRAME_X(k, 0) = proc;
    FRAME_X(k, 1) = next;
    FRAME_X(k, 2) = rev;
    FRAME_X(k, 3) = FIXNUM(foreach);
    L.m.kont = k;
    set_apply(proc, arglist);
}

static void machine_map(value args, int foreach)
{
    value proc = CAR(args);
    value lists = CDR(args);
    if (lists == S_NIL)
        lisp_error("%s: expected at least one list", foreach ? "for-each" : "map");
    map_step(proc, lists, S_NIL, foreach);
}

static void machine_force(value args)
{
    value p = CAR(args);
    if (!IS_PTR(p) || VTYPE(p) != T_PROMISE)
        lisp_error("force: expected a promise");
    if (TRUTHY(PROM_DONE(p))) {
        set_return(PROM_VAL(p));
        return;
    }
    value k = make_frame(FR_FORCE, L.m.kont, 1);
    FRAME_X(k, 0) = p;
    L.m.kont = k;
    set_eval(PROM_EXPR(p), PROM_ENV(p));
}

static void machine_eval(value args)
{
    value env = CDR(args) != S_NIL ? CAR(CDR(args)) : S_NIL;
    set_eval(CAR(args), env);
}

static void load_step(value port, value fname, value last)
{
    int line = 1, col = 1;
    value form = lisp_read_located(port, &line, &col);
    if (form == S_EOF) {
        port_close(port);
        set_return(last);
        return;
    }
    if (form == S_INCOMPLETE) {
        port_close(port);
        lisp_error("load: unexpected end of file");
    }
    L.current_loc = make_location(fname, line, col + 1);
    value k = make_frame(FR_LOAD, L.m.kont, 2);
    FRAME_X(k, 0) = port;
    FRAME_X(k, 1) = fname;
    L.m.kont = k;
    set_eval(form, S_NIL);
}

static void machine_load(value args)
{
    value pathv = CAR(args);
    if (!IS_PTR(pathv) || VTYPE(pathv) != T_STRING)
        lisp_error("load: expected a string path");
    char path[256];
    size_t len = STR_LEN(pathv);
    if (len >= sizeof(path))
        lisp_error("load: path too long");
    memcpy(path, STR_BYTES(pathv), len);
    path[len] = '\0';

    int fd = lisp_plat_open(path, 0, 0);
    if (fd < 0)
        lisp_error("load: cannot open %s", path);
    value port = make_port(PORT_FILE_IN, fd);
    load_step(port, make_string_cstr(path), S_VOID);
}

/* ------------------------------------------------------------------ */
/* Winders and continuation re-entry                                   */
/* ------------------------------------------------------------------ */

static void start_rewind(value target, value target_w, value val, int action,
                         value cont)
{
    value common = L.winders;
    while (common != S_NIL && !memq_list(common, target_w))
        common = CDR(common);

    value enter = S_NIL;
    for (value w = target_w; w != common; w = CDR(w))
        enter = cons(CAR(w), enter);

    /* The computation outside the target is abandoned: drop its registers so
     * the collector can reclaim it (important when unwinding on OOM).  The
     * continuation chain is left to the caller: it must already point at
     * something that can handle a further raise. */
    L.m.expr = S_FALSE;
    L.m.env = S_NIL;
    L.m.val = S_UNDEF;
    L.m.proc = S_FALSE;
    L.m.args = S_NIL;

    value f = make_frame(FR_REWIND, L.m.kont, 6);
    FRAME_X(f, 0) = L.winders;   /* winders to leave */
    FRAME_X(f, 1) = enter;       /* winders to enter, outermost first */
    FRAME_X(f, 2) = target;
    FRAME_X(f, 3) = val;
    FRAME_X(f, 4) = FIXNUM(action);
    FRAME_X(f, 5) = cont;
    L.m.kont = f;
    rewind_step(f);
}

static void rewind_step(value f)
{
    value leave = FRAME_X(f, 0);
    value enter = FRAME_X(f, 1);

    if (leave != S_NIL) {
        value w = CAR(leave);
        L.winders = CDR(leave);
        value nf = make_frame(FR_REWIND, S_NIL, 6);
        FRAME_X(nf, 0) = CDR(leave);
        FRAME_X(nf, 1) = enter;
        FRAME_X(nf, 2) = FRAME_X(f, 2);
        FRAME_X(nf, 3) = FRAME_X(f, 3);
        FRAME_X(nf, 4) = FRAME_X(f, 4);
        FRAME_X(nf, 5) = FRAME_X(f, 5);
        L.m.kont = nf;
        set_apply(CDR(w), S_NIL);
        return;
    }

    if (enter != S_NIL) {
        value w = CAR(enter);
        L.winders = cons(w, L.winders);
        value nf = make_frame(FR_REWIND, S_NIL, 6);
        FRAME_X(nf, 0) = S_NIL;
        FRAME_X(nf, 1) = CDR(enter);
        FRAME_X(nf, 2) = FRAME_X(f, 2);
        FRAME_X(nf, 3) = FRAME_X(f, 3);
        FRAME_X(nf, 4) = FRAME_X(f, 4);
        FRAME_X(nf, 5) = FRAME_X(f, 5);
        L.m.kont = nf;
        set_apply(CAR(w), S_NIL);
        return;
    }

    value target = FRAME_X(f, 2);
    value val = FRAME_X(f, 3);
    int action = (int)FIXNUM_VAL(FRAME_X(f, 4));

    if (action == ACT_RAISE) {
        L.in_error = 0;
        value g = target;
        value clause_expr = FRAME_X(g, 0);
        value clause_env = FRAME_X(g, 1);
        L.winders = FRAME_X(g, 2);
        L.m.kont = FRAME_NEXT(g);
        ENV_VAL(clause_env, 0) = FRAME_X(f, 3);
        set_eval(clause_expr, clause_env);
        return;
    }

    value k = FRAME_X(f, 5);
    if (CONT_RUN(k) != CURRENT_RUN->id) {
        L.m.pending_reason = PENDING_CONT;
        L.m.pending_k = k;
        L.m.pending_val = val;
        longjmp(CURRENT_RUN->jb, 1);
    }
    L.m.kont = target;
    set_return(val);
}

/* ------------------------------------------------------------------ */
/* Raises, runs and the public entry points                           */
/* ------------------------------------------------------------------ */

static void lisp_raise_outer(value v) __attribute__((noreturn));

static void lisp_raise_outer(value v)
{
    LispHandler *h = L.handlers;
    if (h) {
        unwind_winders(h->winders);
        L.winders = h->winders;
        longjmp(h->jb, 1);
    }
    lisp_print_error(v, L.cur_err);
    lisp_plat_fatal();
}

/* Walk the continuation chain collecting the pending procedure calls
 * (innermost first) for the error's backtrace. */
static value capture_backtrace(void)
{
    value out = S_NIL, tail = S_NIL;
    int n = 0;
    for (value k = L.m.kont; k != S_NIL && n < 16; k = FRAME_NEXT(k)) {
        if (FRAME_TAG(k) != FR_CALL)
            continue;
        value cell = cons(FRAME_X(k, 0), S_NIL);
        if (tail == S_NIL) out = cell; else SET_CDR(tail, cell);
        tail = cell;
        n++;
    }
    return out;
}

static int capturing_bt;

void lisp_raise(value v)
{
    L.raised = v;
    if (IS_PTR(v) && VTYPE(v) == T_ERROR && ERR_BT(v) == S_FALSE && L.run &&
        !capturing_bt) {
        capturing_bt = 1;
        ERR_BT(v) = capture_backtrace();
        capturing_bt = 0;
    }
    if (L.run) {
        L.m.pending_reason = PENDING_RAISE;
        longjmp(CURRENT_RUN->jb, 1);
    }
    lisp_raise_outer(v);
}

static int machine_handle_raise(void)
{
    value v = L.raised;
    L.m.pending_reason = PENDING_NONE;

    value g = L.m.kont;
    while (g != S_NIL && FRAME_TAG(g) != FR_GUARD)
        g = FRAME_NEXT(g);
    if (g == S_NIL)
        return 0;

    value clause_expr = FRAME_X(g, 0);
    value clause_env = FRAME_X(g, 1);
    value guard_winders = FRAME_X(g, 2);

    L.raised = S_UNDEF;
    /* Drop the abandoned chain: under heap exhaustion the frames above the
     * guard are garbage now. */
    L.m.kont = FRAME_NEXT(g);

    if (L.winders == guard_winders) {
        /* Nothing to rewind: deliver the handler without allocating. */
        L.in_error = 0;
        ENV_VAL(clause_env, 0) = v;
        set_eval(clause_expr, clause_env);
        return 1;
    }

    L.in_error = 1;
    start_rewind(g, guard_winders, v, ACT_RAISE, S_FALSE);
    return 1;
}

static MachineRun *find_run(int id)
{
    for (MachineRun *r = CURRENT_RUN; r; r = r->prev)
        if (r->id == id)
            return r;
    return NULL;
}

static value machine_run(int mode, value a, value b, value env)
{
    MachineRun run;

    if (L.eval_depth >= L.eval_max_depth)
        lisp_error("evaluation recursion limit exceeded");

    run.prev = CURRENT_RUN;
    run.id = ++L.run_counter;
    run.eval_depth = L.eval_depth;
    if (run.prev)
        run.prev->suspended = L.m;

    L.eval_depth++;
    L.run = &run;

    L.m.pending_reason = PENDING_NONE;
    L.m.pending_k = S_UNDEF;
    L.m.pending_val = S_UNDEF;
    /* Do not leave uninitialised words around: the collector scans this
     * frame conservatively and could retain garbage. */
    run.suspended.expr = S_FALSE;
    run.suspended.env = S_NIL;
    run.suspended.val = S_UNDEF;
    run.suspended.proc = S_FALSE;
    run.suspended.args = S_NIL;
    run.suspended.kont = S_NIL;
    run.suspended.mode = M_DONE;
    run.suspended.pending_reason = PENDING_NONE;
    run.suspended.pending_k = S_UNDEF;
    run.suspended.pending_val = S_UNDEF;
    L.m.kont = make_frame(FR_BOTTOM, S_NIL, 1);
    FRAME_X(L.m.kont, 0) = FIXNUM(run.id);
    if (mode == M_EVAL) {
        L.m.expr = a;
        L.m.env = env;
    } else {
        L.m.proc = a;
        L.m.args = b;
    }
    L.m.mode = mode;

    for (;;) {
        if (setjmp(run.jb) == 0) {
            machine_loop();
            break;
        }
        if (L.m.pending_reason == PENDING_RAISE) {
            if (machine_handle_raise())
                continue;
            L.in_error = 0;
            L.run = run.prev;
            L.eval_depth = run.eval_depth;
            if (run.prev)
                longjmp(run.prev->jb, 1);
            L.m.pending_reason = PENDING_NONE;
            lisp_raise_outer(L.raised);
        } else if (L.m.pending_reason == PENDING_CONT) {
            value k = L.m.pending_k;
            if (CONT_RUN(k) == run.id) {
                value v = L.m.pending_val;
                L.m.pending_reason = PENDING_NONE;
                L.m.pending_k = S_UNDEF;
                L.m.pending_val = S_UNDEF;
                L.m.kont = CONT_CHAIN(k);
                L.winders = CONT_WINDERS(k);
                set_return(v);
                continue;
            }
            MachineRun *t = find_run(CONT_RUN(k));
            if (!t) {
                L.m.pending_reason = PENDING_NONE;
                lisp_error("continuation invoked outside its extent");
            }
            L.run = t;
            longjmp(t->jb, 1);
        }
    }

    value result = L.m.val;
    L.run = run.prev;
    L.eval_depth = run.eval_depth;
    if (run.prev)
        L.m = run.prev->suspended;
    return result;
}

value lisp_eval(value expr, value env)
{
    return machine_run(M_EVAL, expr, S_NIL, env);
}

value lisp_eval_global(value expr)
{
    return lisp_eval(expr, S_NIL);
}

value lisp_apply(value proc, value args)
{
    return machine_run(M_APPLY, proc, args, S_NIL);
}

value lisp_apply_argv(value proc, int argc, value *argv)
{
    value args = S_NIL;
    for (int i = argc - 1; i >= 0; i--)
        args = cons(argv[i], args);
    return lisp_apply(proc, args);
}

/* C-level boundary: run proc, converting an escaping error into a result. */
int lisp_call_guarded(value proc, value *result)
{
    LispHandler h;
    LispHandler *volatile prev = L.handlers;
    int volatile saved_depth = L.eval_depth;
    value volatile saved_winders = L.winders;

    h.prev = prev;
    h.winders = saved_winders;
    h.depth = saved_depth;
    L.handlers = &h;

    if (setjmp(h.jb) == 0) {
        value r = lisp_apply(proc, S_NIL);
        L.handlers = prev;
        *result = r;
        return 0;
    }

    L.handlers = prev;
    L.eval_depth = saved_depth;
    L.winders = saved_winders;
    *result = L.raised;
    L.raised = S_UNDEF;
    return -1;
}
/* ------------------------------------------------------------------ */
/* Control primitives                                                 */
/* ------------------------------------------------------------------ */

/* The following procedures are executed by the machine loop itself (see
 * apply_step); the C bodies are only fallbacks and never run in practice. */
static value prim_apply(value args)
{
    machine_apply_prim(args);
    return S_UNDEF;
}

static value prim_call_cc(value args)
{
    machine_call_cc(args);
    return S_UNDEF;
}

static value prim_dynamic_wind(value args)
{
    machine_dynamic_wind(args);
    return S_UNDEF;
}

static value prim_values(value args)
{
    int n = lisp_list_length(args);
    if (n < 0)
        lisp_error("values: improper argument list");
    if (n == 1)
        return CAR(args);
    value v = lisp_alloc(T_VALUES, (uint32_t)(1 + n));
    VPAY(v)[0] = (value)n;
    int i = 0;
    for (value a = args; a != S_NIL; a = CDR(a))
        VPAY(v)[1 + i++] = CAR(a);
    return v;
}

static value prim_call_with_values(value args)
{
    machine_cwv(args);
    return S_UNDEF;
}

static value prim_eval(value args)
{
    machine_eval(args);
    return S_UNDEF;
}

value lisp_load_file(const char *path)
{
    int fd = lisp_plat_open(path, 0, 0);
    if (fd < 0)
        lisp_error("load: cannot open %s", path);
    value port = make_port(PORT_FILE_IN, fd);
    value fname = make_string_cstr(path);
    value result = S_VOID;
    for (;;) {
        int line = 1, col = 1;
        value form = lisp_read_located(port, &line, &col);
        if (form == S_EOF)
            break;
        if (form == S_INCOMPLETE)
            lisp_error("load: unexpected end of file in %s", path);
        L.current_loc = make_location(fname, line, col + 1);
        result = lisp_eval(form, S_NIL);
    }
    port_close(port);
    return result;
}

static value prim_load(value args)
{
    machine_load(args);
    return S_UNDEF;
}

value lisp_load_string(const char *src)
{
    value port = make_string_input_port(src, strlen(src));
    value result = S_VOID;
    for (;;) {
        int line = 1, col = 1;
        value form = lisp_read_located(port, &line, &col);
        if (form == S_EOF)
            break;
        if (form == S_INCOMPLETE)
            lisp_error("unexpected end of input");
        L.current_loc = make_location(S_FALSE, line, col + 1);
        result = lisp_eval(form, S_NIL);
    }
    return result;
}

static value prim_error(value args)
{
    value msg = CAR(args);
    value irritants = CDR(args);
    lisp_raise(make_error(msg, irritants));
}

static value prim_raise(value args)
{
    lisp_raise(CAR(args));
}

static value prim_error_object_p(value args)
{
    value v = CAR(args);
    return (IS_PTR(v) && VTYPE(v) == T_ERROR) ? S_TRUE : S_FALSE;
}

static value prim_error_object_message(value args)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_ERROR)
        lisp_error("error-object-message: expected an error object");
    return ERR_MSG(v);
}

static value prim_error_object_irritants(value args)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_ERROR)
        lisp_error("error-object-irritants: expected an error object");
    return ERR_IRR(v);
}

/* Extension: (error-object-location e) => (file line column) or #f. */
static value prim_error_object_location(value args)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_ERROR)
        lisp_error("error-object-location: expected an error object");
    value loc = ERR_LOC(v);
    if (!IS_PTR(loc) || VTYPE(loc) != T_LOC)
        return S_FALSE;
    return list3(LOC_FILE(loc), FIXNUM(LOC_LINE(loc)), FIXNUM(LOC_COL(loc)));
}

/* Extension: (error-object-backtrace e) => procedures, innermost first. */
static value prim_error_object_backtrace(value args)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_ERROR)
        lisp_error("error-object-backtrace: expected an error object");
    value bt = ERR_BT(v);
    return bt == S_FALSE ? S_NIL : bt;
}

static value error_kind_p(value args, const char *kind)
{
    value v = CAR(args);
    if (!IS_PTR(v) || VTYPE(v) != T_ERROR)
        return S_FALSE;
    return ERR_KIND(v) == lisp_intern(kind) ? S_TRUE : S_FALSE;
}

static value prim_read_error_p(value args)
{
    return error_kind_p(args, "read");
}

static value prim_file_error_p(value args)
{
    return error_kind_p(args, "file");
}

static value prim_force(value args)
{
    machine_force(args);
    return S_UNDEF;
}

static value prim_promise_p(value args)
{
    value v = CAR(args);
    return (IS_PTR(v) && VTYPE(v) == T_PROMISE) ? S_TRUE : S_FALSE;
}

static value prim_make_promise(value args)
{
    value v = CAR(args);
    if (IS_PTR(v) && VTYPE(v) == T_PROMISE)
        return v;
    value p = make_promise(S_UNDEF, S_NIL);
    PROM_VAL(p) = v;
    PROM_DONE(p) = S_TRUE;
    return p;
}

static value prim_map(value args)
{
    machine_map(args, 0);
    return S_UNDEF;
}

static value prim_for_each(value args)
{
    machine_map(args, 1);
    return S_UNDEF;
}

static const LispPrim eval_prims[] LISP_FLASH = {
    { "apply", prim_apply, 2, -1 },
    { "call/cc", prim_call_cc, 1, 1 },
    { "call-with-current-continuation", prim_call_cc, 1, 1 },
    { "dynamic-wind", prim_dynamic_wind, 3, 3 },
    { "values", prim_values, 0, -1 },
    { "call-with-values", prim_call_with_values, 2, 2 },
    { "map", prim_map, 2, -1 },
    { "for-each", prim_for_each, 2, -1 },
    { "eval", prim_eval, 1, 2 },
    { "load", prim_load, 1, 1 },
    { "error", prim_error, 1, -1 },
    { "raise", prim_raise, 1, 1 },
    { "error-object?", prim_error_object_p, 1, 1 },
    { "error-object-message", prim_error_object_message, 1, 1 },
    { "error-object-irritants", prim_error_object_irritants, 1, 1 },
    { "error-object-location", prim_error_object_location, 1, 1 },
    { "error-object-backtrace", prim_error_object_backtrace, 1, 1 },
    { "read-error?", prim_read_error_p, 1, 1 },
    { "file-error?", prim_file_error_p, 1, 1 },
    { "force", prim_force, 1, 1 },
    { "promise?", prim_promise_p, 1, 1 },
    { "make-promise", prim_make_promise, 1, 1 },
};

void lisp_eval_init(void)
{
    lisp_define_prims(eval_prims, sizeof(eval_prims) / sizeof(eval_prims[0]));
}
