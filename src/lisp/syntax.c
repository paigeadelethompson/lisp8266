/*
 * syntax.c - R7RS syntax-rules: pattern matching and template expansion.
 *
 * Pattern variables are stored in an alist of (name depth . value-tree)
 * entries.  A variable matched under N ellipses has depth N and its value is
 * nested lists of forms, one level per ellipsis.  Template expansion descends
 * one level per ellipsis, in parallel for every variable in the repeated
 * subtemplate.
 *
 * Hygiene: every identifier introduced by a template is renamed to a fresh
 * interned symbol whose global cell holds an alias object (target identifier,
 * macro definition environment).  Binding forms in the expansion bind the
 * fresh symbol normally, while free occurrences resolve through the alias to
 * the definition-site binding.  Quoted data is not renamed.
 */
#include <string.h>

#include "lisp/lisp.h"

typedef struct {
    value map;  /* alist of (original . alias) for this expansion */
    value env;  /* definition environment */
    int rename; /* 0 while inside a quoted datum */
} RenameCtx;

static int is_pair(value v)
{
    return IS_PTR(v) && VTYPE(v) == T_PAIR;
}

static value ellipsis_sym(void)
{
    return lisp_intern("...");
}

static value underscore_sym(void)
{
    return lisp_intern("_");
}

/* ------------------------------------------------------------------ */
/* Bindings                                                            */
/* ------------------------------------------------------------------ */

static value make_binding(value var, int depth, value tree)
{
    return cons(var, cons(FIXNUM(depth), tree));
}

static value bind_ref(value binds, value var)
{
    for (; binds != S_NIL; binds = CDR(binds)) {
        value entry = CAR(binds);
        if (CAR(entry) == var)
            return entry;
    }
    return S_FALSE;
}

static int binding_depth(value entry)
{
    return (int)FIXNUM_VAL(CAR(CDR(entry)));
}

static value binding_tree(value entry)
{
    return CDR(CDR(entry));
}

static int memq_local(value x, value list)
{
    for (; list != S_NIL; list = CDR(list))
        if (CAR(list) == x)
            return 1;
    return 0;
}

/* Append the per-repetition bindings; each variable's tree gains a level. */
static int merge_reps(value *binds, value reps)
{
    for (value r = reps; r != S_NIL; r = CDR(r)) {
        for (value e = CAR(r); e != S_NIL; e = CDR(e)) {
            value entry = CAR(e);
            value var = CAR(entry);
            int depth = binding_depth(entry);
            value tree = binding_tree(entry);
            value existing = bind_ref(*binds, var);
            if (existing == S_FALSE) {
                *binds = cons(make_binding(var, depth + 1, cons(tree, S_NIL)),
                              *binds);
            } else {
                if (binding_depth(existing) != depth + 1)
                    return 0;
                value lst = binding_tree(existing);
                value cell = cons(tree, S_NIL);
                if (lst == S_NIL) {
                    VPAY(existing)[2] = cell;
                } else {
                    value t = lst;
                    while (CDR(t) != S_NIL)
                        t = CDR(t);
                    SET_CDR(t, cell);
                }
            }
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Pattern matching                                                    */
/* ------------------------------------------------------------------ */

static int match_inner(value pat, value form, value lits, value *binds);

static int match_list(value pat, value form, value lits, value *binds)
{
    value b = *binds;

    while (is_pair(pat)) {
        if (is_pair(CDR(pat)) && CAR(CDR(pat)) == ellipsis_sym()) {
            value sub = CAR(pat);
            value after = CDR(CDR(pat));

            int flen = 0;
            for (value f = form; is_pair(f); f = CDR(f))
                flen++;

            for (int k = flen; k >= 0; k--) {
                value tmp = b;
                value reps = S_NIL, rt = S_NIL;
                value ff = form;
                int ok = 1;
                for (int j = 0; j < k; j++) {
                    value rep = S_NIL;
                    if (!match_inner(sub, CAR(ff), lits, &rep)) {
                        ok = 0;
                        break;
                    }
                    value cell = cons(rep, S_NIL);
                    if (rt == S_NIL) reps = cell; else SET_CDR(rt, cell);
                    rt = cell;
                    ff = CDR(ff);
                }
                if (!ok)
                    continue;
                if (!merge_reps(&tmp, reps))
                    continue;
                if (match_list(after, ff, lits, &tmp)) {
                    *binds = tmp;
                    return 1;
                }
            }
            return 0;
        }
        if (!is_pair(form))
            return 0;
        if (!match_inner(CAR(pat), CAR(form), lits, &b))
            return 0;
        pat = CDR(pat);
        form = CDR(form);
    }

    if (pat == S_NIL) {
        if (form == S_NIL) {
            *binds = b;
            return 1;
        }
        return 0;
    }
    if (match_inner(pat, form, lits, &b)) {
        *binds = b;
        return 1;
    }
    return 0;
}

static int match_inner(value pat, value form, value lits, value *binds)
{
    if (IS_PTR(pat) && VTYPE(pat) == T_SYMBOL) {
        if (pat == underscore_sym()) {
            return 1;
        }
        if (memq_local(pat, lits)) {
            /* a literal matches by identity after hygiene resolution */
            return lisp_resolve_id(form) == lisp_resolve_id(pat) ? 1 : 0;
        }        value existing = bind_ref(*binds, pat);
        if (existing != S_FALSE) {
            /* repeated variable: compare the matched forms */
            if (binding_depth(existing) != 0)
                return 0;
            value prev = binding_tree(existing);
            value port1 = make_string_output_port();
            value port2 = make_string_output_port();
            lisp_write(prev, port1, 0);
            lisp_write(form, port2, 0);
            if (PORT_LEN(port1) != PORT_LEN(port2) ||
                memcmp(BV_BYTES(PORT_BUF(port1)), BV_BYTES(PORT_BUF(port2)),
                       (size_t)PORT_LEN(port1)) != 0)
                return 0;
            return 1;
        }
        *binds = cons(make_binding(pat, 0, form), *binds);
        return 1;
    }

    if (is_pair(pat))
        return match_list(pat, form, lits, binds);

    /* self-evaluating literal (number, string, ...) */
    if (IS_PTR(pat) && IS_PTR(form) && VTYPE(pat) == VTYPE(form)) {
        switch (VTYPE(pat)) {
        case T_STRING:
            return STR_LEN(pat) == STR_LEN(form) &&
                   memcmp(STR_BYTES(pat), STR_BYTES(form), STR_LEN(pat)) == 0;
        case T_VECTOR: {
            if (VEC_LEN(pat) != VEC_LEN(form))
                return 0;
            for (uint32_t i = 0; i < VEC_LEN(pat); i++)
                if (VEC_REF(pat, i) != VEC_REF(form, i))
                    return 0;
            return 1;
        }
        default:
            return pat == form;
        }
    }
    return pat == form;
}

static int match_top(value pat, value form, value lits, value *binds)
{
    value b = S_NIL;
    if (!match_inner(pat, form, lits, &b))
        return 0;
    *binds = b;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Template expansion                                                  */
/* ------------------------------------------------------------------ */

static value expand_template(value tmpl, value binds, RenameCtx *ctx);

static void collect_deep_vars(value tmpl, value binds, value *acc)
{
    if (IS_PTR(tmpl) && VTYPE(tmpl) == T_SYMBOL) {
        value b = bind_ref(binds, tmpl);
        if (b != S_FALSE && binding_depth(b) > 0 && !memq_local(tmpl, *acc))
            *acc = cons(tmpl, *acc);
        return;
    }
    if (is_pair(tmpl)) {
        collect_deep_vars(CAR(tmpl), binds, acc);
        collect_deep_vars(CDR(tmpl), binds, acc);
        return;
    }
    if (IS_PTR(tmpl) && VTYPE(tmpl) == T_VECTOR)
        for (uint32_t i = 0; i < VEC_LEN(tmpl); i++)
            collect_deep_vars(VEC_REF(tmpl, i), binds, acc);
}

static int tree_length(value tree)
{
    int n = 0;
    while (tree != S_NIL) {
        n++;
        tree = CDR(tree);
    }
    return n;
}

static value tree_ref(value tree, int i)
{
    while (i-- > 0)
        tree = CDR(tree);
    return CAR(tree);
}

static value expand_repetition(value sub, value binds, RenameCtx *ctx)
{
    value vars = S_NIL;
    collect_deep_vars(sub, binds, &vars);
    if (vars == S_NIL)
        lisp_error("syntax-rules: no pattern variable under ellipsis");

    int count = -1;
    for (value v = vars; v != S_NIL; v = CDR(v)) {
        value b = bind_ref(binds, CAR(v));
        int len = tree_length(binding_tree(b));
        if (count < 0)
            count = len;
        else if (count != len)
            lisp_error("syntax-rules: mismatched ellipsis lengths");
    }

    value out = S_NIL, tail = S_NIL;
    for (int i = 0; i < count; i++) {
        value nb = binds;
        for (value v = vars; v != S_NIL; v = CDR(v)) {
            value b = bind_ref(binds, CAR(v));
            nb = cons(make_binding(CAR(v), binding_depth(b) - 1,
                                   tree_ref(binding_tree(b), i)), nb);
        }
        value item = expand_template(sub, nb, ctx);
        value cell = cons(item, S_NIL);
        if (tail == S_NIL) out = cell; else SET_CDR(tail, cell);
        tail = cell;
    }
    return out;
}

/* Rename an identifier introduced by the template: one fresh alias per
 * expansion, remembering the macro definition environment. */
static value rename_identifier(value sym, RenameCtx *ctx)
{
    if (!ctx->rename)
        return sym;
    for (value m = ctx->map; m != S_NIL; m = CDR(m)) {
        if (CAR(CAR(m)) == sym)
            return CDR(CAR(m));
    }
    value alias = lisp_gensym("%h");
    SYM_GLOBAL(alias) = make_alias(sym, ctx->env);
    ctx->map = cons(cons(sym, alias), ctx->map);
    return alias;
}

static value expand_template(value tmpl, value binds, RenameCtx *ctx)
{
    if (IS_PTR(tmpl) && VTYPE(tmpl) == T_SYMBOL) {
        value b = bind_ref(binds, tmpl);
        if (b == S_FALSE)
            return rename_identifier(tmpl, ctx);
        if (binding_depth(b) != 0)
            lisp_error("syntax-rules: too few ellipses in template");
        return binding_tree(b);
    }
    if (is_pair(tmpl)) {
        if (is_pair(CDR(tmpl)) && CAR(CDR(tmpl)) == ellipsis_sym()) {
            value repeated = expand_repetition(CAR(tmpl), binds, ctx);
            value rest = expand_template(CDR(CDR(tmpl)), binds, ctx);
            if (repeated == S_NIL)
                return rest;
            value tail = repeated;
            while (CDR(tail) != S_NIL)
                tail = CDR(tail);
            SET_CDR(tail, rest);
            return repeated;
        }
        /* Quoted data is not code: pattern variables are still substituted,
         * but introduced identifiers keep their names. */
        int quoted = ctx->rename && lisp_resolve_id(CAR(tmpl)) == S_QUOTE;
        if (quoted)
            ctx->rename = 0;
        value a = expand_template(CAR(tmpl), binds, ctx);
        value d = expand_template(CDR(tmpl), binds, ctx);
        if (quoted)
            ctx->rename = 1;
        return cons(a, d);
    }
    if (IS_PTR(tmpl) && VTYPE(tmpl) == T_VECTOR) {
        value lst = S_NIL;
        for (uint32_t i = VEC_LEN(tmpl); i > 0; i--)
            lst = cons(VEC_REF(tmpl, i - 1), lst);
        value expanded = expand_template(lst, binds, ctx);
        int n = 0;
        for (value l = expanded; l != S_NIL; l = CDR(l))
            n++;
        value v = make_vector((uint32_t)n);
        int i = 0;
        for (value l = expanded; l != S_NIL; l = CDR(l))
            VEC_SET(v, i++, CAR(l));
        return v;
    }
    return tmpl;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

value lisp_make_syntax(value spec, value env)
{
    if (!is_pair(spec) || lisp_resolve_id(CAR(spec)) != lisp_intern("syntax-rules"))
        lisp_error("define-syntax: expected (syntax-rules ...)");
    value literals = CAR(CDR(spec));
    value rules = CDR(CDR(spec));
    if (lisp_list_length(literals) < 0)
        lisp_error("syntax-rules: bad literals list");
    value s = lisp_alloc(T_SYNTAX, 3);
    VPAY(s)[0] = literals;
    VPAY(s)[1] = rules;
    VPAY(s)[2] = env;
    return s;
}

value lisp_syntax_expand(value sx, value form)
{
    value literals = VPAY(sx)[0];
    value rules = VPAY(sx)[1];
    for (value r = rules; r != S_NIL; r = CDR(r)) {
        value rule = CAR(r);
        if (!is_pair(rule) || !is_pair(CDR(rule)))
            lisp_error("syntax-rules: malformed rule");
        value binds = S_NIL;
        if (match_top(CAR(rule), form, literals, &binds)) {
            RenameCtx ctx;
            ctx.map = S_NIL;
            ctx.env = VPAY(sx)[2];
            ctx.rename = 1;
            return expand_template(CAR(CDR(rule)), binds, &ctx);
        }
    }
    lisp_error("syntax-rules: no matching pattern");
}
