/*
 * eval.c - evaluator, special forms, macro expansion, errors,
 *          continuations and the control-flow primitives.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lisp/lisp.h"

value lisp_eval_guard(value expr, value env);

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

void lisp_raise(value v)
{
    L.raised = v;
    LispHandler *h = L.handlers;
    if (h) {
        unwind_winders(h->winders);
        L.winders = h->winders;
        longjmp(h->jb, 1);
    }
    /* No handler: print and stop. */
    lisp_print_error(v, L.cur_err);
    lisp_plat_fatal();
}

void lisp_print_error(value err, value port)
{
    port_write_bytes(port, "Error: ", 7);
    if (IS_PTR(err) && VTYPE(err) == T_ERROR)
        lisp_write(ERR_MSG(err), port, 1);
    else
        lisp_write(err, port, 0);
    port_write_char(port, '\n');

    if (IS_PTR(err) && VTYPE(err) == T_ERROR) {
        value loc = ERR_LOC(err);
        if (IS_PTR(loc) && VTYPE(loc) == T_LOC) {
            port_write_bytes(port, "  at ", 5);
            value f = LOC_FILE(loc);
            if (IS_PTR(f) && VTYPE(f) == T_STRING)
                port_write_bytes(port, STR_BYTES(f), STR_LEN(f));
            else
                port_write_bytes(port, "<unknown>", 9);
            char buf[32];
            int n = snprintf(buf, sizeof(buf), ":%d:%d\n",
                             LOC_LINE(loc), LOC_COL(loc));
            port_write_bytes(port, buf, (size_t)n);
        }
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
/* Procedural core                                                    */
/* ------------------------------------------------------------------ */

static value make_closure(value params, value body, value env)
{
    value c = lisp_alloc(T_CLOSURE, 4);
    CLO_PARAMS(c) = params;
    CLO_BODY(c) = body;
    CLO_ENV(c) = env;
    CLO_LOC(c) = L.current_loc;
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

static value eval_define(value expr, value env)
{
    value target = CAR(CDR(expr));
    value name = is_pair(target) ? CAR(target) : target;

    /* A definition is only allowed at the top level or in a body whose
     * leading definitions were pre-scanned into a frame; otherwise it is
     * an error (R7RS) instead of silently polluting the global env. */
    if (env != S_NIL) {
        value owner;
        if (env_find(name, env, &owner) < 0) {
            char buf[48];
            sym_to_cbuf(name, buf, sizeof(buf));
            lisp_error("definition in expression context: %s", buf);
        }
    }

    if (is_pair(target)) {
        value params = CDR(target);
        value lam = cons(S_LAMBDA, cons(params, CDR(CDR(expr))));
        value v = lisp_eval(lam, env);
        lisp_env_define(env, name, v);
    } else {
        value rest = CDR(CDR(expr));
        value v = rest == S_NIL ? S_VOID : lisp_eval(CAR(rest), env);
        lisp_env_define(env, target, v);
    }
    return S_VOID;
}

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

static value eval_sequence(value body, value env)
{
    env = prescan_defines(body, env);
    value result = S_VOID;
    while (body != S_NIL) {
        value form = CAR(body);
        if (is_define_form(form))
            eval_define(form, env);
        else
            result = lisp_eval(form, env);
        body = CDR(body);
    }
    return result;
}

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

static value invoke_continuation(value k, value val)
{
    if (!TRUTHY(CONT_VALID(k)))
        lisp_error("continuation invoked outside its dynamic extent");
    CONT_VALID(k) = S_FALSE;
    unwind_winders(CONT_WINDERS(k));
    L.winders = CONT_WINDERS(k);
    L.cont_value = val;
    L.eval_depth = CONT_DEPTH(k);
    longjmp(*CONT_JB(k), 1);
}

static value call_prim(value proc, value args)
{
    const LispPrim *d = PRIM_DEF(proc);
    int argc = lisp_list_length(args);
    if (argc < 0)
        lisp_error("%s: improper argument list", d->name);
    if (argc < d->min_args || (d->max_args >= 0 && argc > d->max_args))
        lisp_error("%s: wrong number of arguments (%d)", d->name, argc);
    return d->fn(args);
}

value lisp_apply(value proc, value args)
{
    if (!IS_PTR(proc))
        lisp_error("attempt to call a non-procedure");
    switch (VTYPE(proc)) {
    case T_PRIMITIVE:
        return call_prim(proc, args);
    case T_CLOSURE: {
        value env = bind_closure(proc, args);
        return eval_sequence(CLO_BODY(proc), env);
    }
    case T_CONTINUATION:
        if (lisp_list_length(args) != 1)
            lisp_error("continuation: expected 1 argument");
        return invoke_continuation(proc, CAR(args));
    default:
        lisp_error("attempt to call a non-procedure");
    }
}

value lisp_apply_argv(value proc, int argc, value *argv)
{
    value args = S_NIL;
    for (int i = argc - 1; i >= 0; i--)
        args = cons(argv[i], args);
    return lisp_apply(proc, args);
}

static value eval_args(value args, value env)
{
    value head = S_NIL, tail = S_NIL;
    while (args != S_NIL) {
        if (!is_pair(args))
            lisp_error("bad argument list");
        value v = lisp_eval(CAR(args), env);
        value cell = cons(v, S_NIL);
        if (tail == S_NIL)
            head = cell;
        else
            SET_CDR(tail, cell);
        tail = cell;
        args = CDR(args);
    }
    return head;
}

value lisp_eval(value expr, value env)
{
    if (L.eval_depth >= L.eval_max_depth)
        lisp_error("evaluation recursion limit exceeded");
    L.eval_depth++;

    value result = S_VOID;
    int expansions = 0;
    static uint32_t safe_counter;

    for (;;) {
        if ((++safe_counter & 0x3FFu) == 0) {
            if (lisp_plat_break_requested())
                lisp_error("interrupted");
            lisp_plat_idle();
        }
        if (is_pair(expr)) {
            value expanded = expand_once(expr);
            if (expanded != expr) {
                if (++expansions > 1000)
                    lisp_error("macro expansion limit exceeded");
                expr = expanded;
                continue;
            }
            expansions = 0;

            value head = CAR(expr);
            if (IS_PTR(head) && VTYPE(head) == T_SYMBOL) {
                value kw = lisp_resolve_id(head);
                if (kw == S_QUOTE) {
                    result = strip_aliases(CAR(CDR(expr)));
                    goto done;
                }
                if (kw == S_IF) {
                    value test = lisp_eval(CAR(CDR(expr)), env);
                    if (TRUTHY(test)) {
                        expr = CAR(CDR(CDR(expr)));
                    } else {
                        value alt = CDR(CDR(CDR(expr)));
                        expr = alt == S_NIL ? S_VOID : CAR(alt);
                    }
                    continue;
                }
                if (kw == S_LAMBDA) {
                    result = make_closure(CAR(CDR(expr)), CDR(CDR(expr)), env);
                    goto done;
                }
                if (kw == S_DEFINE) {
                    result = eval_define(expr, env);
                    goto done;
                }
                if (kw == S_SET) {
                    value name = CAR(CDR(expr));
                    value v = lisp_eval(CAR(CDR(CDR(expr))), env);
                    lisp_env_set(name, v, env);
                    result = S_VOID;
                    goto done;
                }
                if (kw == S_BEGIN) {
                    value body = CDR(expr);
                    if (body == S_NIL) {
                        result = S_VOID;
                        goto done;
                    }
                    while (CDR(body) != S_NIL) {
                        lisp_eval(CAR(body), env);
                        body = CDR(body);
                    }
                    expr = CAR(body);
                    continue;
                }
                if (kw == S_DEFINE_MACRO) {
                    value target = CAR(CDR(expr));
                    value clo;
                    if (is_pair(target))
                        clo = make_closure(CDR(target), CDR(CDR(expr)), env);
                    else
                        clo = lisp_eval(CAR(CDR(expr)), env);
                    if (!IS_PTR(clo) || VTYPE(clo) != T_CLOSURE)
                        lisp_error("define-macro: expected a procedure");
                    value m = lisp_alloc(T_MACRO, 1);
                    MACRO_CLOSURE(m) = clo;
                    lisp_env_define(env, is_pair(target) ? CAR(target) : target, m);
                    result = S_VOID;
                    goto done;
                }
                if (kw == S_DEFINE_SYNTAX) {
                    value name = CAR(CDR(expr));
                    value sx = lisp_make_syntax(CAR(CDR(CDR(expr))), env);
                    lisp_env_define(env, name, sx);
                    result = S_VOID;
                    goto done;
                }
                if (kw == S_GUARD) {
                    result = lisp_eval_guard(expr, env);
                    goto done;
                }
                if (kw == S_DELAY) {
                    result = make_promise(CAR(CDR(expr)), env);
                    goto done;
                }
            }

            /* application */
            value proc = lisp_eval(head, env);
            value args = eval_args(CDR(expr), env);

            if (IS_PTR(proc) && VTYPE(proc) == T_CLOSURE) {
                env = bind_closure(proc, args);
                value body = CLO_BODY(proc);
                env = prescan_defines(body, env);
                if (body == S_NIL) {
                    result = S_VOID;
                    goto done;
                }
                while (CDR(body) != S_NIL) {
                    value form = CAR(body);
                    if (is_define_form(form))
                        eval_define(form, env);
                    else
                        lisp_eval(form, env);
                    body = CDR(body);
                }
                expr = CAR(body);
                continue;
            }
            result = lisp_apply(proc, args);
            goto done;
        }

        if (IS_PTR(expr) && VTYPE(expr) == T_SYMBOL)
            result = lisp_env_lookup(expr, env);
        else
            result = expr;
        goto done;
    }

done:
    L.eval_depth--;
    return result;
}

value lisp_eval_global(value expr)
{
    return lisp_eval(expr, S_NIL);
}

/* ------------------------------------------------------------------ */
/* guard                                                              */
/* ------------------------------------------------------------------ */

value lisp_eval_guard(value expr, value env)
{
    value spec = CAR(CDR(expr));
    value var = CAR(spec);
    value clauses = CDR(spec);
    value body = CDR(CDR(expr));

    LispHandler h;
    LispHandler *volatile prev = L.handlers;
    int volatile saved_depth = L.eval_depth;
    value volatile saved_winders = L.winders;

    h.prev = prev;
    h.winders = saved_winders;
    h.depth = saved_depth;
    L.handlers = &h;

    if (setjmp(h.jb) == 0) {
        value r = eval_sequence(body, env);
        L.handlers = prev;
        return r;
    }

    L.handlers = prev;
    L.eval_depth = saved_depth;
    L.winders = saved_winders;

    value raised = L.raised;
    L.raised = S_UNDEF;

    value frame = lisp_env_new(env, 1);
    ENV_SYM(frame, 0) = var;
    ENV_VAL(frame, 0) = raised;
    return lisp_eval(cons(S_COND, clauses), frame);
}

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

static value prim_apply(value args)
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
    return lisp_apply(proc, append2(head, last));
}

static value prim_call_cc(value args)
{
    value proc = CAR(args);
    uint32_t jmp_words = (uint32_t)((sizeof(jmp_buf) + sizeof(value) - 1) / sizeof(value));
    value k = lisp_alloc(T_CONTINUATION, 3 + jmp_words);
    CONT_WINDERS(k) = L.winders;
    VPAY(k)[1] = (value)L.eval_depth;
    CONT_VALID(k) = S_TRUE;

    if (setjmp(*CONT_JB(k)) == 0) {
        value r = lisp_apply(proc, cons(k, S_NIL));
        /* the continuation is only valid during its dynamic extent */
        CONT_VALID(k) = S_FALSE;
        return r;
    }

    value v = L.cont_value;
    L.cont_value = S_UNDEF;
    return v;
}

static value prim_dynamic_wind(value args)
{
    value before = CAR(args);
    value thunk = CAR(CDR(args));
    value after = CAR(CDR(CDR(args)));

    lisp_apply(before, S_NIL);
    value w = cons(before, after);
    L.winders = cons(w, L.winders);
    value r = lisp_apply(thunk, S_NIL);
    L.winders = CDR(L.winders);
    lisp_apply(after, S_NIL);
    return r;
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
    value producer = CAR(args);
    value consumer = CAR(CDR(args));
    value r = lisp_apply(producer, S_NIL);
    if (IS_PTR(r) && VTYPE(r) == T_VALUES) {
        int n = (int)VALUES_COUNT(r);
        value list = S_NIL;
        for (int i = n - 1; i >= 0; i--)
            list = cons(VALUES_REF(r, i), list);
        return lisp_apply(consumer, list);
    }
    return lisp_apply(consumer, cons(r, S_NIL));
}

static value prim_eval(value args)
{
    value env = CDR(args) != S_NIL ? CAR(CDR(args)) : S_NIL;
    return lisp_eval(CAR(args), env);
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
    value pathv = CAR(args);
    if (!IS_PTR(pathv) || VTYPE(pathv) != T_STRING)
        lisp_error("load: expected a string path");
    char path[256];
    size_t len = STR_LEN(pathv);
    if (len >= sizeof(path))
        lisp_error("load: path too long");
    memcpy(path, STR_BYTES(pathv), len);
    path[len] = '\0';
    return lisp_load_file(path);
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
    value p = CAR(args);
    if (!IS_PTR(p) || VTYPE(p) != T_PROMISE)
        lisp_error("force: expected a promise");
    if (TRUTHY(PROM_DONE(p)))
        return PROM_VAL(p);
    value v = lisp_eval(PROM_EXPR(p), PROM_ENV(p));
    PROM_VAL(p) = v;
    PROM_DONE(p) = S_TRUE;
    return v;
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

static const LispPrim eval_prims[] LISP_FLASH = {
    { "apply", prim_apply, 2, -1 },
    { "call/cc", prim_call_cc, 1, 1 },
    { "call-with-current-continuation", prim_call_cc, 1, 1 },
    { "dynamic-wind", prim_dynamic_wind, 3, 3 },
    { "values", prim_values, 0, -1 },
    { "call-with-values", prim_call_with_values, 2, 2 },
    { "eval", prim_eval, 1, 2 },
    { "load", prim_load, 1, 1 },
    { "error", prim_error, 1, -1 },
    { "raise", prim_raise, 1, 1 },
    { "error-object?", prim_error_object_p, 1, 1 },
    { "error-object-message", prim_error_object_message, 1, 1 },
    { "error-object-irritants", prim_error_object_irritants, 1, 1 },
    { "error-object-location", prim_error_object_location, 1, 1 },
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
