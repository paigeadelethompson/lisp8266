/*
 * prim.c - core primitives: data types, lists, numbers, strings, vectors.
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <ctype.h>
#include <stdlib.h>

#include "lisp/lisp.h"

#define ARG(i) lisp_arg(args, i)

static int is_pair(value v)
{
    return IS_PTR(v) && VTYPE(v) == T_PAIR;
}

static value nth_or_nil(value list, int i)
{
    while (i-- > 0) {
        if (!is_pair(list))
            return S_NIL;
        list = CDR(list);
    }
    return is_pair(list) ? CAR(list) : S_NIL;
}

static value need_pair(value v, const char *who)
{
    if (!is_pair(v))
        lisp_error("%s: expected a pair", who);
    return v;
}

static value need_string(value v, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_STRING)
        lisp_error("%s: expected a string", who);
    return v;
}

static value need_vector(value v, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_VECTOR)
        lisp_error("%s: expected a vector", who);
    return v;
}

static value need_bytevector(value v, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_BYTEVECTOR)
        lisp_error("%s: expected a bytevector", who);
    return v;
}

static int is_number(value v)
{
    return IS_FIXNUM(v) ||
           (IS_PTR(v) && (VTYPE(v) == T_INTEGER || VTYPE(v) == T_FLONUM));
}

static int is_exact(value v)
{
    return IS_FIXNUM(v) || (IS_PTR(v) && VTYPE(v) == T_INTEGER);
}

static value need_number(value v, const char *who)
{
    if (!is_number(v))
        lisp_error("%s: expected a number", who);
    return v;
}

static int64_t need_exact(value v, const char *who)
{
    if (IS_FIXNUM(v))
        return (int64_t)FIXNUM_VAL(v);
    if (IS_PTR(v) && VTYPE(v) == T_INTEGER)
        return (int64_t)INT_VAL(v);
    lisp_error("%s: expected an exact integer", who);
}

static int32_t need_i32(value v, const char *who)
{
    int64_t x = need_exact(v, who);
    if (x < INT32_MIN || x > INT32_MAX)
        lisp_error("%s: integer out of range", who);
    return (int32_t)x;
}

static int need_index(value v, const char *who)
{
    int64_t i = need_exact(v, who);
    if (i < 0 || i > 0x7FFFFFFF)
        lisp_error("%s: index out of range", who);
    return (int)i;
}

static double num_to_double(value v)
{
    if (IS_FIXNUM(v))
        return (double)FIXNUM_VAL(v);
    if (VTYPE(v) == T_INTEGER)
        return (double)INT_VAL(v);
    return flonum_get(v);
}

static int args_all_exact(value args)
{
    for (; args != S_NIL; args = CDR(args))
        if (!is_exact(CAR(args)))
            return 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Equality and predicates                                             */
/* ------------------------------------------------------------------ */

static value prim_eq(value args)
{
    value a = ARG(0), b = ARG(1);
    if (IS_FIXNUM(a) && IS_FIXNUM(b))
        return a == b ? S_TRUE : S_FALSE;
    if (IS_CHAR(a) && IS_CHAR(b))
        return a == b ? S_TRUE : S_FALSE;
    return a == b ? S_TRUE : S_FALSE;
}

static value prim_eqv(value args)
{
    value a = ARG(0), b = ARG(1);
    if (a == b)
        return S_TRUE;
    if (is_number(a) && is_number(b)) {
        if (is_exact(a) != is_exact(b))
            return S_FALSE;
        if (is_exact(a))
            return need_exact(a, "eqv?") == need_exact(b, "eqv?")
                ? S_TRUE : S_FALSE;
        return num_to_double(a) == num_to_double(b) ? S_TRUE : S_FALSE;
    }
    if (IS_CHAR(a) && IS_CHAR(b))
        return CHAR_VAL(a) == CHAR_VAL(b) ? S_TRUE : S_FALSE;
    return S_FALSE;
}

static value equal_rec(value a, value b, int depth)
{
    if (a == b)
        return S_TRUE;
    if (depth > 100)
        return S_FALSE;
    if (is_number(a) && is_number(b))
        return prim_eqv(cons(a, cons(b, S_NIL)));
    if (!IS_PTR(a) || !IS_PTR(b))
        return S_FALSE;
    if (VTYPE(a) != VTYPE(b))
        return S_FALSE;
    switch (VTYPE(a)) {
    case T_PAIR:
        if (equal_rec(CAR(a), CAR(b), depth + 1) == S_FALSE)
            return S_FALSE;
        return equal_rec(CDR(a), CDR(b), depth + 1);
    case T_STRING:
        return (STR_LEN(a) == STR_LEN(b) &&
                memcmp(STR_BYTES(a), STR_BYTES(b), STR_LEN(a)) == 0)
            ? S_TRUE : S_FALSE;
    case T_VECTOR: {
        if (VEC_LEN(a) != VEC_LEN(b))
            return S_FALSE;
        for (uint32_t i = 0; i < VEC_LEN(a); i++)
            if (equal_rec(VEC_REF(a, i), VEC_REF(b, i), depth + 1) == S_FALSE)
                return S_FALSE;
        return S_TRUE;
    }
    case T_BYTEVECTOR:
        return (BV_LEN(a) == BV_LEN(b) &&
                memcmp(BV_BYTES(a), BV_BYTES(b), BV_LEN(a)) == 0)
            ? S_TRUE : S_FALSE;
    default:
        return S_FALSE;
    }
}

static value prim_equal(value args)
{
    return equal_rec(ARG(0), ARG(1), 0);
}

static value prim_not(value args)
{
    return ARG(0) == S_FALSE ? S_TRUE : S_FALSE;
}

static value prim_boolean_p(value args)
{
    value v = ARG(0);
    return (v == S_TRUE || v == S_FALSE) ? S_TRUE : S_FALSE;
}

static value prim_boolean_eq(value args)
{
    value a = ARG(0);
    if (a != S_TRUE && a != S_FALSE)
        lisp_error("boolean=?: expected a boolean");
    for (value rest = CDR(args); rest != S_NIL; rest = CDR(rest)) {
        value b = CAR(rest);
        if (b != S_TRUE && b != S_FALSE)
            lisp_error("boolean=?: expected a boolean");
        if (b != a)
            return S_FALSE;
    }
    return S_TRUE;
}

static value prim_procedure_p(value args)
{
    value v = ARG(0);
    if (!IS_PTR(v))
        return S_FALSE;
    uint32_t t = VTYPE(v);
    return (t == T_CLOSURE || t == T_PRIMITIVE || t == T_CONTINUATION)
        ? S_TRUE : S_FALSE;
}

static value prim_pair_p(value args)
{
    return is_pair(ARG(0)) ? S_TRUE : S_FALSE;
}

static value prim_null_p(value args)
{
    return ARG(0) == S_NIL ? S_TRUE : S_FALSE;
}

static value prim_list_p(value args)
{
    return lisp_list_length(ARG(0)) >= 0 ? S_TRUE : S_FALSE;
}

static value prim_symbol_p(value args)
{
    value v = ARG(0);
    return (IS_PTR(v) && VTYPE(v) == T_SYMBOL) ? S_TRUE : S_FALSE;
}

static value prim_string_p(value args)
{
    value v = ARG(0);
    return (IS_PTR(v) && VTYPE(v) == T_STRING) ? S_TRUE : S_FALSE;
}

static value prim_char_p(value args)
{
    return IS_CHAR(ARG(0)) ? S_TRUE : S_FALSE;
}

static value prim_number_p(value args)
{
    return is_number(ARG(0)) ? S_TRUE : S_FALSE;
}

static value prim_integer_p(value args)
{
    value v = ARG(0);
    if (is_exact(v))
        return S_TRUE;
    if (IS_PTR(v) && VTYPE(v) == T_FLONUM) {
        double d = flonum_get(v);
        return (d == floor(d) && !isinf(d) && !isnan(d)) ? S_TRUE : S_FALSE;
    }
    return S_FALSE;
}

static value prim_exact_p(value args)
{
    return is_exact(ARG(0)) ? S_TRUE : S_FALSE;
}

static value prim_inexact_p(value args)
{
    value v = ARG(0);
    return (IS_PTR(v) && VTYPE(v) == T_FLONUM) ? S_TRUE : S_FALSE;
}

static value prim_vector_p(value args)
{
    value v = ARG(0);
    return (IS_PTR(v) && VTYPE(v) == T_VECTOR) ? S_TRUE : S_FALSE;
}

static value prim_bytevector_p(value args)
{
    value v = ARG(0);
    return (IS_PTR(v) && VTYPE(v) == T_BYTEVECTOR) ? S_TRUE : S_FALSE;
}

static value prim_void_p(value args)
{
    return ARG(0) == S_VOID ? S_TRUE : S_FALSE;
}

static value prim_void(value args)
{
    (void)args;
    return S_VOID;
}

/* ------------------------------------------------------------------ */
/* Pairs and lists                                                     */
/* ------------------------------------------------------------------ */

static value prim_cons(value args)
{
    return cons(ARG(0), ARG(1));
}

static value prim_car(value args)
{
    return CAR(need_pair(ARG(0), "car"));
}

static value prim_cdr(value args)
{
    return CDR(need_pair(ARG(0), "cdr"));
}

static value prim_set_car(value args)
{
    SET_CAR(need_pair(ARG(0), "set-car!"), ARG(1));
    return S_VOID;
}

static value prim_set_cdr(value args)
{
    SET_CDR(need_pair(ARG(0), "set-cdr!"), ARG(1));
    return S_VOID;
}

static value prim_list(value args)
{
    return args;
}

static value prim_length(value args)
{
    int n = lisp_list_length(ARG(0));
    if (n < 0)
        lisp_error("length: expected a proper list");
    return FIXNUM(n);
}

static value prim_append(value args)
{
    if (args == S_NIL)
        return S_NIL;
    value result = S_NIL, tail = S_NIL;
    while (CDR(args) != S_NIL) {
        value l = CAR(args);
        for (; l != S_NIL; l = CDR(l)) {
            if (!is_pair(l))
                lisp_error("append: expected a list");
            value cell = cons(CAR(l), S_NIL);
            if (tail == S_NIL) result = cell; else SET_CDR(tail, cell);
            tail = cell;
        }
        args = CDR(args);
    }
    if (tail == S_NIL)
        return CAR(args);
    SET_CDR(tail, CAR(args));
    return result;
}

static value prim_reverse(value args)
{
    value l = ARG(0);
    value r = S_NIL;
    while (l != S_NIL) {
        if (!is_pair(l))
            lisp_error("reverse: expected a proper list");
        r = cons(CAR(l), r);
        l = CDR(l);
    }
    return r;
}

static value prim_list_tail(value args)
{
    value l = ARG(0);
    int k = need_index(ARG(1), "list-tail");
    while (k-- > 0) {
        if (!is_pair(l))
            lisp_error("list-tail: index out of range");
        l = CDR(l);
    }
    return l;
}

static value prim_list_ref(value args)
{
    value l = ARG(0);
    int k = need_index(ARG(1), "list-ref");
    while (k-- > 0) {
        if (!is_pair(l))
            lisp_error("list-ref: index out of range");
        l = CDR(l);
    }
    if (!is_pair(l))
        lisp_error("list-ref: index out of range");
    return CAR(l);
}

static value prim_list_copy(value args)
{
    value l = ARG(0);
    value head = S_NIL, tail = S_NIL;
    for (; is_pair(l); l = CDR(l)) {
        value cell = cons(CAR(l), S_NIL);
        if (tail == S_NIL) head = cell; else SET_CDR(tail, cell);
        tail = cell;
    }
    if (tail == S_NIL)
        return l;
    SET_CDR(tail, l);
    return head;
}

static value mem_generic(value args, int mode)
{
    value x = ARG(0);
    value l = ARG(1);
    while (l != S_NIL) {
        if (!is_pair(l))
            lisp_error("member: expected a list");
        value item = CAR(l);
        int match = 0;
        if (mode == 0) match = (item == x);
        else if (mode == 1) match = (prim_eqv(cons(item, cons(x, S_NIL))) == S_TRUE);
        else match = (equal_rec(item, x, 0) == S_TRUE);
        if (match)
            return l;
        l = CDR(l);
    }
    return S_FALSE;
}

static value prim_memq(value args) { return mem_generic(args, 0); }
static value prim_memv(value args) { return mem_generic(args, 1); }
static value prim_member(value args) { return mem_generic(args, 2); }

static value ass_generic(value args, int mode)
{
    value x = ARG(0);
    value l = ARG(1);
    while (l != S_NIL) {
        if (!is_pair(l) || !is_pair(CAR(l)))
            lisp_error("assoc: expected an association list");
        value entry = CAR(l);
        value key = CAR(entry);
        int match = 0;
        if (mode == 0) match = (key == x);
        else if (mode == 1) match = (prim_eqv(cons(key, cons(x, S_NIL))) == S_TRUE);
        else match = (equal_rec(key, x, 0) == S_TRUE);
        if (match)
            return entry;
        l = CDR(l);
    }
    return S_FALSE;
}

static value prim_assq(value args) { return ass_generic(args, 0); }
static value prim_assv(value args) { return ass_generic(args, 1); }
static value prim_assoc(value args) { return ass_generic(args, 2); }

/* ------------------------------------------------------------------ */
/* Numbers                                                             */
/* ------------------------------------------------------------------ */

/* UB-free signed overflow helpers (GCC 4.8 lacks __builtin_*_overflow). */
static int add_ovf(int64_t a, int64_t b, int64_t *r)
{
    uint64_t ur = (uint64_t)a + (uint64_t)b;
    *r = (int64_t)ur;
    return ((a ^ *r) & (b ^ *r)) < 0;
}

static int sub_ovf(int64_t a, int64_t b, int64_t *r)
{
    uint64_t ur = (uint64_t)a - (uint64_t)b;
    *r = (int64_t)ur;
    return ((a ^ b) & (a ^ *r)) < 0;
}

static int mul_ovf(int64_t a, int64_t b, int64_t *r)
{
    /* exact 64x64->64 with overflow detection, using 32-bit limbs only
     * (no 64-bit division helpers on the 32-bit target) */
    uint64_t ua = a < 0 ? (uint64_t)(-(a + 1)) + 1 : (uint64_t)a;
    uint64_t ub = b < 0 ? (uint64_t)(-(b + 1)) + 1 : (uint64_t)b;
    uint32_t al = (uint32_t)ua, ah = (uint32_t)(ua >> 32);
    uint32_t bl = (uint32_t)ub, bh = (uint32_t)(ub >> 32);
    uint64_t p0 = (uint64_t)al * bl;
    uint64_t p1 = (uint64_t)al * bh;
    uint64_t p2 = (uint64_t)ah * bl;
    uint64_t p3 = (uint64_t)ah * bh;
    uint64_t mid = (p0 >> 32) + (uint32_t)p1 + (uint32_t)p2;
    uint64_t hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
    uint64_t lo = (mid << 32) | (uint32_t)p0;
    int neg = (a < 0) != (b < 0);
    if (hi != 0)
        return 1;
    if (neg ? lo > ((uint64_t)1 << 63) : lo > (((uint64_t)1 << 63) - 1))
        return 1;
    *r = neg ? (int64_t)(0 - lo) : (int64_t)lo;
    return 0;
}

static value prim_add(value args)
{
    if (args_all_exact(args)) {
        int64_t acc = 0;
        int overflow = 0;
        for (value a = args; a != S_NIL; a = CDR(a)) {
            int64_t x = need_exact(CAR(a), "+");
            if (add_ovf(acc, x, &acc)) {
                overflow = 1;
                break;
            }
        }
        if (!overflow)
            return make_integer(acc);
    }
    double acc = 0;
    for (value a = args; a != S_NIL; a = CDR(a))
        acc += num_to_double(need_number(CAR(a), "+"));
    return make_flonum(acc);
}

static value prim_mul(value args)
{
    if (args_all_exact(args)) {
        int64_t acc = 1;
        int overflow = 0;
        for (value a = args; a != S_NIL; a = CDR(a)) {
            int64_t x = need_exact(CAR(a), "*");
            if (mul_ovf(acc, x, &acc)) {
                overflow = 1;
                break;
            }
        }
        if (!overflow)
            return make_integer(acc);
    }
    double acc = 1;
    for (value a = args; a != S_NIL; a = CDR(a))
        acc *= num_to_double(need_number(CAR(a), "*"));
    return make_flonum(acc);
}

static value prim_sub(value args)
{
    if (args == S_NIL)
        lisp_error("-: expected at least one argument");
    if (args_all_exact(args)) {
        int64_t acc = need_exact(CAR(args), "-");
        value rest = CDR(args);
        if (rest == S_NIL)
            return make_integer(-acc);
        int overflow = 0;
        for (value a = rest; a != S_NIL; a = CDR(a)) {
            int64_t x = need_exact(CAR(a), "-");
            if (sub_ovf(acc, x, &acc)) {
                overflow = 1;
                break;
            }
        }
        if (!overflow)
            return make_integer(acc);
    }
    double acc = num_to_double(need_number(CAR(args), "-"));
    value rest = CDR(args);
    if (rest == S_NIL)
        return make_flonum(-acc);
    for (value a = rest; a != S_NIL; a = CDR(a))
        acc -= num_to_double(need_number(CAR(a), "-"));
    return make_flonum(acc);
}

static value prim_div(value args)
{
    if (args == S_NIL)
        lisp_error("/: expected at least one argument");
    if (args_all_exact(args)) {
        int32_t acc = need_i32(CAR(args), "/");
        value rest = CDR(args);
        if (rest == S_NIL) {
            if (acc == 0)
                lisp_error("/: division by zero");
            return acc == 1 || acc == -1
                ? make_integer(acc) : make_flonum(1.0 / (double)acc);
        }
        int exact = 1;
        for (value a = rest; a != S_NIL; a = CDR(a)) {
            int32_t x = need_i32(CAR(a), "/");
            if (x == 0)
                lisp_error("/: division by zero");
            if (exact && !(acc == INT32_MIN && x == -1) && acc % x == 0)
                acc /= x;
            else
                exact = 0;
            if (!exact)
                break;
        }
        if (exact)
            return make_integer(acc);
        double d = (double)need_i32(CAR(args), "/");
        for (value a = rest; a != S_NIL; a = CDR(a))
            d /= (double)need_i32(CAR(a), "/");
        return make_flonum(d);
    }
    double acc = num_to_double(need_number(CAR(args), "/"));
    value rest = CDR(args);
    if (rest == S_NIL)
        return make_flonum(1.0 / acc);
    for (value a = rest; a != S_NIL; a = CDR(a))
        acc /= num_to_double(need_number(CAR(a), "/"));
    return make_flonum(acc);
}

static value prim_quotient(value args)
{
    int32_t a = need_i32(ARG(0), "quotient");
    int32_t b = need_i32(ARG(1), "quotient");
    if (b == 0)
        lisp_error("quotient: division by zero");
    if (a == INT32_MIN && b == -1)
        return make_integer(2147483648LL);
    return make_integer(a / b);
}

static value prim_remainder(value args)
{
    int32_t a = need_i32(ARG(0), "remainder");
    int32_t b = need_i32(ARG(1), "remainder");
    if (b == 0)
        lisp_error("remainder: division by zero");
    if (a == INT32_MIN && b == -1)
        return make_integer(0);
    return make_integer(a % b);
}

static value prim_modulo(value args)
{
    int32_t a = need_i32(ARG(0), "modulo");
    int32_t b = need_i32(ARG(1), "modulo");
    if (b == 0)
        lisp_error("modulo: division by zero");
    if (a == INT32_MIN && b == -1)
        return make_integer(0);
    int32_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0)))
        r += b;
    return make_integer(r);
}

static int cmp_numbers(value a, value b)
{
    if (is_exact(a) && is_exact(b)) {
        int64_t x = need_exact(a, "compare"), y = need_exact(b, "compare");
        return x < y ? -1 : x > y ? 1 : 0;
    }
    double x = num_to_double(a), y = num_to_double(b);
    return x < y ? -1 : x > y ? 1 : 0;
}

static value cmp_chain(value args, int mode)
{
    value a = ARG(0);
    for (value rest = CDR(args); rest != S_NIL; rest = CDR(rest)) {
        value b = CAR(rest);
        need_number(a, "comparison");
        need_number(b, "comparison");
        int c = cmp_numbers(a, b);
        int ok = (mode == 0 && c == 0) || (mode == 1 && c < 0) ||
                 (mode == 2 && c > 0) || (mode == 3 && c <= 0) ||
                 (mode == 4 && c >= 0);
        if (!ok)
            return S_FALSE;
        a = b;
    }
    return S_TRUE;
}

static value prim_num_eq(value args) { return cmp_chain(args, 0); }
static value prim_lt(value args) { return cmp_chain(args, 1); }
static value prim_gt(value args) { return cmp_chain(args, 2); }
static value prim_le(value args) { return cmp_chain(args, 3); }
static value prim_ge(value args) { return cmp_chain(args, 4); }

static value prim_abs(value args)
{
    value v = need_number(ARG(0), "abs");
    if (is_exact(v)) {
        int64_t x = need_exact(v, "abs");
        return make_integer(x < 0 ? -x : x);
    }
    return make_flonum(fabs(num_to_double(v)));
}

static value prim_min_max(value args, int want_max)
{
    value best = need_number(ARG(0), want_max ? "max" : "min");
    for (value rest = CDR(args); rest != S_NIL; rest = CDR(rest)) {
        value v = need_number(CAR(rest), want_max ? "max" : "min");
        int c = cmp_numbers(v, best);
        if ((want_max && c > 0) || (!want_max && c < 0))
            best = v;
    }
    return best;
}

static value prim_min(value args) { return prim_min_max(args, 0); }
static value prim_max(value args) { return prim_min_max(args, 1); }

static value prim_zero_p(value args)
{
    value v = need_number(ARG(0), "zero?");
    return (is_exact(v) ? need_exact(v, "zero?") == 0 : num_to_double(v) == 0)
        ? S_TRUE : S_FALSE;
}

static value prim_positive_p(value args)
{
    value v = need_number(ARG(0), "positive?");
    return (is_exact(v) ? need_exact(v, "positive?") > 0 : num_to_double(v) > 0)
        ? S_TRUE : S_FALSE;
}

static value prim_negative_p(value args)
{
    value v = need_number(ARG(0), "negative?");
    return (is_exact(v) ? need_exact(v, "negative?") < 0 : num_to_double(v) < 0)
        ? S_TRUE : S_FALSE;
}

static value prim_odd_p(value args)
{
    value v = need_number(ARG(0), "odd?");
    if (is_exact(v))
        return (need_exact(v, "odd?") & 1) ? S_TRUE : S_FALSE;
    double d = num_to_double(v);
    if (d != floor(d))
        return S_FALSE;
    if (d >= -9e15 && d <= 9e15)
        return (((int64_t)d) & 1) ? S_TRUE : S_FALSE;
    return ((d / 2.0) != floor(d / 2.0)) ? S_TRUE : S_FALSE;
}

static value prim_even_p(value args)
{
    value v = need_number(ARG(0), "even?");
    if (is_exact(v))
        return (need_exact(v, "even?") & 1) ? S_FALSE : S_TRUE;
    double d = num_to_double(v);
    if (d != floor(d))
        return S_FALSE;
    if (d >= -9e15 && d <= 9e15)
        return (((int64_t)d) & 1) ? S_FALSE : S_TRUE;
    return ((d / 2.0) == floor(d / 2.0)) ? S_TRUE : S_FALSE;
}

static value prim_exact_to_inexact(value args)
{
    value v = need_number(ARG(0), "exact->inexact");
    return is_exact(v) ? make_flonum((double)need_exact(v, "exact->inexact")) : v;
}

static value prim_inexact_to_exact(value args)
{
    value v = need_number(ARG(0), "inexact->exact");
    if (is_exact(v))
        return v;
    double d = num_to_double(v);
    double r = d < 0 ? ceil(d) : floor(d);
    if (r != d || r < -2147483648.0 || r > 2147483647.0)
        return make_flonum(d);
    return make_integer((int64_t)r);
}

static value prim_exact(value args)
{
    return prim_inexact_to_exact(args);
}

static value prim_inexact(value args)
{
    return prim_exact_to_inexact(args);
}

static value prim_floor(value args)
{
    value v = need_number(ARG(0), "floor");
    return is_exact(v) ? v : make_flonum(floor(num_to_double(v)));
}

static value prim_ceiling(value args)
{
    value v = need_number(ARG(0), "ceiling");
    return is_exact(v) ? v : make_flonum(ceil(num_to_double(v)));
}

static value prim_truncate(value args)
{
    value v = need_number(ARG(0), "truncate");
    return is_exact(v) ? v : make_flonum(trunc(num_to_double(v)));
}

static value prim_round(value args)
{
    value v = need_number(ARG(0), "round");
    if (is_exact(v))
        return v;
    double d = num_to_double(v);
    double r = floor(d);
    double frac = d - r;
    if (frac > 0.5)
        r += 1;
    else if (frac == 0.5 && r >= -9e15 && r <= 9e15 && (((int64_t)r) & 1))
        r += 1;
    return make_flonum(r);
}

static value prim_sqrt(value args)
{
    value v = need_number(ARG(0), "sqrt");
    if (is_exact(v)) {
        int64_t x = need_exact(v, "sqrt");
        if (x >= 0) {
            int64_t r = (int64_t)sqrt((double)x);
            while (r * r > x) r--;
            while ((r + 1) * (r + 1) <= x) r++;
            if (r * r == x)
                return make_integer(r);
        }
    }
    return make_flonum(sqrt(num_to_double(v)));
}

static value prim_expt(value args)
{
    value a = need_number(ARG(0), "expt");
    value b = need_number(ARG(1), "expt");
    if (is_exact(a) && is_exact(b)) {
        int64_t base = need_exact(a, "expt");
        int64_t e = need_exact(b, "expt");
        if (e >= 0 && e < 63) {
            int64_t acc = 1;
            int overflow = 0;
            for (int64_t i = 0; i < e; i++)
                if (mul_ovf(acc, base, &acc)) { overflow = 1; break; }
            if (!overflow)
                return make_integer(acc);
        }
    }
    return make_flonum(pow(num_to_double(a), num_to_double(b)));
}

static value prim_bitwise(value args, int mode)
{
    int64_t acc = need_exact(ARG(0), "bitwise");
    if (mode == 3)
        return make_integer(~acc);
    for (value rest = CDR(args); rest != S_NIL; rest = CDR(rest)) {
        int64_t x = need_exact(CAR(rest), "bitwise");
        if (mode == 0) acc &= x;
        else if (mode == 1) acc |= x;
        else acc ^= x;
    }
    return make_integer(acc);
}

static value prim_bitand(value args) { return prim_bitwise(args, 0); }
static value prim_bitor(value args) { return prim_bitwise(args, 1); }
static value prim_bitxor(value args) { return prim_bitwise(args, 2); }
static value prim_bitnot(value args) { return prim_bitwise(args, 3); }

static value prim_arithmetic_shift(value args)
{
    int64_t x = need_exact(ARG(0), "arithmetic-shift");
    int64_t n = need_exact(ARG(1), "arithmetic-shift");
    if (n >= 0) {
        if (n > 62)
            return make_integer(0);
        return make_integer(x << n);
    }
    return make_integer(x >> (-n));
}

static void int_to_radix(int32_t n, int radix, char *buf, size_t bufsize)
{
    static const char digits[] LISP_FLASH = "0123456789abcdef";
    char tmp[34];
    int i = 0;
    int neg = n < 0;
    uint32_t u = neg ? (uint32_t)(-(int64_t)n) : (uint32_t)n;
    if (u == 0)
        tmp[i++] = '0';
    while (u) {
        tmp[i++] = digits[u % (unsigned)radix];
        u /= (unsigned)radix;
    }
    size_t o = 0;
    if (neg && o < bufsize - 1)
        buf[o++] = '-';
    while (i > 0 && o < bufsize - 1)
        buf[o++] = tmp[--i];
    buf[o] = '\0';
}

static value prim_number_to_string(value args)
{
    value v = need_number(ARG(0), "number->string");
    int radix = CDR(args) != S_NIL ? need_index(CAR(CDR(args)), "number->string") : 10;
    if (radix < 2 || radix > 16)
        lisp_error("number->string: radix must be 2..16");
    char buf[80];
    if (is_exact(v)) {
        int_to_radix(need_i32(v, "number->string"), radix, buf, sizeof(buf));
    } else if (radix != 10) {
        lisp_error("number->string: inexact numbers require radix 10");
    } else {
        double d = num_to_double(v);
        if (isnan(d))
            strcpy(buf, "+nan.0");
        else if (isinf(d))
            strcpy(buf, d > 0 ? "+inf.0" : "-inf.0");
        else {
            snprintf(buf, sizeof(buf), "%.15g", d);
            if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'E'))
                strcat(buf, ".0");
        }
    }
    return make_string_cstr(buf);
}

static value prim_string_to_number(value args)
{
    value s = need_string(ARG(0), "string->number");
    int radix = CDR(args) != S_NIL ? need_index(CAR(CDR(args)), "string->number") : 10;
    char tok[160];
    size_t len = STR_LEN(s);
    if (len + 3 >= sizeof(tok))
        return S_FALSE;
    const char *prefix = "";
    switch (radix) {
    case 10: prefix = ""; break;
    case 16: prefix = "#x"; break;
    case 8: prefix = "#o"; break;
    case 2: prefix = "#b"; break;
    default: return S_FALSE;
    }
    size_t plen = strlen(prefix);
    memcpy(tok, prefix, plen);
    memcpy(tok + plen, STR_BYTES(s), len);
    tok[plen + len] = '\0';
    value out;
    if (lisp_parse_number(tok, plen + len, &out))
        return out;
    return S_FALSE;
}

/* ------------------------------------------------------------------ */
/* Characters                                                          */
/* ------------------------------------------------------------------ */

static value prim_char_to_integer(value args)
{
    value c = ARG(0);
    if (!IS_CHAR(c))
        lisp_error("char->integer: expected a character");
    return FIXNUM(CHAR_VAL(c));
}

static value prim_integer_to_char(value args)
{
    int64_t i = need_exact(ARG(0), "integer->char");
    if (i < 0 || i > 0x10FFFF)
        lisp_error("integer->char: codepoint out of range");
    return CHAR((int)i);
}

static value char_cmp(value args, int mode)
{
    int result = 1;
    value prev = ARG(0);
    for (value rest = CDR(args); rest != S_NIL; rest = CDR(rest)) {
        value b = CAR(rest);
        if (!IS_CHAR(prev) || !IS_CHAR(b))
            lisp_error("char comparison: expected characters");
        int x = CHAR_VAL(prev), y = CHAR_VAL(b);
        int c = x < y ? -1 : x > y ? 1 : 0;
        int ok = (mode == 0 && c == 0) || (mode == 1 && c < 0) ||
                 (mode == 2 && c > 0) || (mode == 3 && c <= 0) ||
                 (mode == 4 && c >= 0);
        if (!ok) result = 0;
        prev = b;
    }
    return result ? S_TRUE : S_FALSE;
}

static value prim_char_eq(value args) { return char_cmp(args, 0); }
static value prim_char_lt(value args) { return char_cmp(args, 1); }
static value prim_char_gt(value args) { return char_cmp(args, 2); }
static value prim_char_le(value args) { return char_cmp(args, 3); }
static value prim_char_ge(value args) { return char_cmp(args, 4); }

static value char_case(value args, int up)
{
    value c = ARG(0);
    if (!IS_CHAR(c))
        lisp_error("char case: expected a character");
    int x = CHAR_VAL(c);
    return CHAR(up ? toupper(x) : tolower(x));
}

static value prim_char_upcase(value args) { return char_case(args, 1); }
static value prim_char_downcase(value args) { return char_case(args, 0); }

static value char_pred(value args, int mode)
{
    int c = CHAR_VAL(ARG(0));
    int r = 0;
    switch (mode) {
    case 0: r = isalpha(c); break;
    case 1: r = isdigit(c); break;
    case 2: r = isspace(c); break;
    case 3: r = isupper(c); break;
    case 4: r = islower(c); break;
    }
    return r ? S_TRUE : S_FALSE;
}

static value prim_char_alphabetic_p(value args) { return char_pred(args, 0); }
static value prim_char_numeric_p(value args) { return char_pred(args, 1); }
static value prim_char_whitespace_p(value args) { return char_pred(args, 2); }
static value prim_char_upper_case_p(value args) { return char_pred(args, 3); }
static value prim_char_lower_case_p(value args) { return char_pred(args, 4); }

/* ------------------------------------------------------------------ */
/* Strings                                                             */
/* ------------------------------------------------------------------ */

static value prim_make_string(value args)
{
    int k = need_index(ARG(0), "make-string");
    int fill = CDR(args) != S_NIL ? CHAR_VAL(CAR(CDR(args))) : ' ';
    value out = lisp_alloc(T_STRING, 1 + (uint32_t)(((size_t)k + sizeof(value) - 1) / sizeof(value)));
    VPAY(out)[0] = (value)k;
    memset(STR_BYTES(out), fill & 0xFF, (size_t)k);
    return out;
}

static value prim_string(value args)
{
    int n = lisp_list_length(args);
    if (n < 0)
        lisp_error("string: expected characters");
    value out = lisp_alloc(T_STRING, 1 + (uint32_t)(((size_t)n + sizeof(value) - 1) / sizeof(value)));
    VPAY(out)[0] = (value)n;
    int i = 0;
    for (value a = args; a != S_NIL; a = CDR(a)) {
        if (!IS_CHAR(CAR(a)))
            lisp_error("string: expected characters");
        STR_BYTES(out)[i++] = (char)CHAR_VAL(CAR(a));
    }
    return out;
}

static value prim_string_length(value args)
{
    return FIXNUM((int)STR_LEN(need_string(ARG(0), "string-length")));
}

static value prim_string_ref(value args)
{
    value s = need_string(ARG(0), "string-ref");
    int i = need_index(ARG(1), "string-ref");
    if ((uint32_t)i >= STR_LEN(s))
        lisp_error("string-ref: index out of range");
    return CHAR((unsigned char)STR_BYTES(s)[i]);
}

static value prim_string_set(value args)
{
    value s = need_string(ARG(0), "string-set!");
    int i = need_index(ARG(1), "string-set!");
    if ((uint32_t)i >= STR_LEN(s))
        lisp_error("string-set!: index out of range");
    int c = CHAR_VAL(ARG(2));
    STR_BYTES(s)[i] = (char)(c & 0xFF);
    return S_VOID;
}

static value string_cmp(value args, int mode)
{
    value prev = need_string(ARG(0), "string comparison");
    for (value rest = CDR(args); rest != S_NIL; rest = CDR(rest)) {
        value b = need_string(CAR(rest), "string comparison");
        uint32_t la = STR_LEN(prev), lb = STR_LEN(b);
        uint32_t n = la < lb ? la : lb;
        int c = memcmp(STR_BYTES(prev), STR_BYTES(b), n);
        if (c == 0)
            c = la < lb ? -1 : la > lb ? 1 : 0;
        int ok = (mode == 0 && c == 0) || (mode == 1 && c < 0) ||
                 (mode == 2 && c > 0) || (mode == 3 && c <= 0) ||
                 (mode == 4 && c >= 0);
        if (!ok)
            return S_FALSE;
        prev = b;
    }
    return S_TRUE;
}

static value prim_string_eq(value args) { return string_cmp(args, 0); }
static value prim_string_lt(value args) { return string_cmp(args, 1); }
static value prim_string_gt(value args) { return string_cmp(args, 2); }
static value prim_string_le(value args) { return string_cmp(args, 3); }
static value prim_string_ge(value args) { return string_cmp(args, 4); }

static value prim_substring(value args)
{
    value s = need_string(ARG(0), "substring");
    int start = need_index(ARG(1), "substring");
    int end = CDR(CDR(args)) != S_NIL ? need_index(CAR(CDR(CDR(args))), "substring")
                                     : (int)STR_LEN(s);
    if (start > end || (uint32_t)end > STR_LEN(s))
        lisp_error("substring: index out of range");
    return make_string(STR_BYTES(s) + start, (size_t)(end - start));
}

static value prim_string_append(value args)
{
    size_t total = 0;
    for (value a = args; a != S_NIL; a = CDR(a))
        total += STR_LEN(need_string(CAR(a), "string-append"));
    value out = lisp_alloc(T_STRING, 1 + (uint32_t)((total + sizeof(value) - 1) / sizeof(value)));
    VPAY(out)[0] = (value)total;
    char *p = STR_BYTES(out);
    for (value a = args; a != S_NIL; a = CDR(a)) {
        value s = CAR(a);
        memcpy(p, STR_BYTES(s), STR_LEN(s));
        p += STR_LEN(s);
    }
    return out;
}

static value prim_string_to_list(value args)
{
    value s = need_string(ARG(0), "string->list");
    value r = S_NIL;
    for (uint32_t i = STR_LEN(s); i > 0; i--)
        r = cons(CHAR((unsigned char)STR_BYTES(s)[i - 1]), r);
    return r;
}

static value prim_list_to_string(value args)
{
    value l = ARG(0);
    int n = lisp_list_length(l);
    if (n < 0)
        lisp_error("list->string: expected a list");
    value out = lisp_alloc(T_STRING, 1 + (uint32_t)(((size_t)n + sizeof(value) - 1) / sizeof(value)));
    VPAY(out)[0] = (value)n;
    int i = 0;
    for (; l != S_NIL; l = CDR(l)) {
        if (!IS_CHAR(CAR(l)))
            lisp_error("list->string: expected characters");
        STR_BYTES(out)[i++] = (char)CHAR_VAL(CAR(l));
    }
    return out;
}

static value prim_string_copy(value args)
{
    value s = need_string(ARG(0), "string-copy");
    value sv = nth_or_nil(args, 1), ev = nth_or_nil(args, 2);
    int start = sv != S_NIL ? need_index(sv, "string-copy") : 0;
    int end = ev != S_NIL ? need_index(ev, "string-copy") : (int)STR_LEN(s);
    if ((uint32_t)start > STR_LEN(s) || start > end || (uint32_t)end > STR_LEN(s))
        lisp_error("string-copy: index out of range");
    return make_string(STR_BYTES(s) + start, (size_t)(end - start));
}

static value prim_string_fill(value args)
{
    value s = need_string(ARG(0), "string-fill!");
    int c = CHAR_VAL(ARG(1));
    memset(STR_BYTES(s), c & 0xFF, STR_LEN(s));
    return S_VOID;
}

static value string_case(value args, int up)
{
    value s = need_string(ARG(0), "string case");
    value out = make_string(STR_BYTES(s), STR_LEN(s));
    char *p = STR_BYTES(out);
    for (uint32_t i = 0; i < STR_LEN(out); i++)
        p[i] = (char)(up ? toupper((unsigned char)p[i])
                        : tolower((unsigned char)p[i]));
    return out;
}

static value prim_string_upcase(value args) { return string_case(args, 1); }
static value prim_string_downcase(value args) { return string_case(args, 0); }

static value prim_string_to_symbol(value args)
{
    value s = need_string(ARG(0), "string->symbol");
    return lisp_intern_n(STR_BYTES(s), STR_LEN(s));
}

static value prim_symbol_to_string(value args)
{
    value v = ARG(0);
    if (!IS_PTR(v) || VTYPE(v) != T_SYMBOL)
        lisp_error("symbol->string: expected a symbol");
    return make_string(SYM_NAME(v), SYM_NAME_LEN(v));
}

static value prim_symbol_eq(value args)
{
    value a = ARG(0), b = ARG(1);
    if (!IS_PTR(a) || VTYPE(a) != T_SYMBOL || !IS_PTR(b) || VTYPE(b) != T_SYMBOL)
        lisp_error("symbol=?: expected symbols");
    return a == b ? S_TRUE : S_FALSE;
}

/* ------------------------------------------------------------------ */
/* Vectors and bytevectors                                             */
/* ------------------------------------------------------------------ */

static value prim_make_vector(value args)
{
    int k = need_index(ARG(0), "make-vector");
    value fill = CDR(args) != S_NIL ? CAR(CDR(args)) : S_FALSE;
    value v = make_vector((uint32_t)k);
    for (int i = 0; i < k; i++)
        VEC_SET(v, i, fill);
    return v;
}

static value prim_vector(value args)
{
    int n = lisp_list_length(args);
    if (n < 0)
        lisp_error("vector: expected a list");
    value v = make_vector((uint32_t)n);
    int i = 0;
    for (value a = args; a != S_NIL; a = CDR(a))
        VEC_SET(v, i++, CAR(a));
    return v;
}

static value prim_vector_length(value args)
{
    return FIXNUM((int)VEC_LEN(need_vector(ARG(0), "vector-length")));
}

static value prim_vector_ref(value args)
{
    value v = need_vector(ARG(0), "vector-ref");
    int i = need_index(ARG(1), "vector-ref");
    if ((uint32_t)i >= VEC_LEN(v))
        lisp_error("vector-ref: index out of range");
    return VEC_REF(v, i);
}

static value prim_vector_set(value args)
{
    value v = need_vector(ARG(0), "vector-set!");
    int i = need_index(ARG(1), "vector-set!");
    if ((uint32_t)i >= VEC_LEN(v))
        lisp_error("vector-set!: index out of range");
    VEC_SET(v, i, ARG(2));
    return S_VOID;
}

static value prim_vector_to_list(value args)
{
    value v = need_vector(ARG(0), "vector->list");
    value r = S_NIL;
    for (uint32_t i = VEC_LEN(v); i > 0; i--)
        r = cons(VEC_REF(v, i - 1), r);
    return r;
}

static value prim_list_to_vector(value args)
{
    value l = ARG(0);
    int n = lisp_list_length(l);
    if (n < 0)
        lisp_error("list->vector: expected a list");
    value v = make_vector((uint32_t)n);
    int i = 0;
    for (; l != S_NIL; l = CDR(l))
        VEC_SET(v, i++, CAR(l));
    return v;
}

static value prim_vector_fill(value args)
{
    value v = need_vector(ARG(0), "vector-fill!");
    for (uint32_t i = 0; i < VEC_LEN(v); i++)
        VEC_SET(v, i, ARG(1));
    return S_VOID;
}

static value prim_vector_copy(value args)
{
    value v = need_vector(ARG(0), "vector-copy");
    value sv = nth_or_nil(args, 1), ev = nth_or_nil(args, 2);
    int start = sv != S_NIL ? need_index(sv, "vector-copy") : 0;
    int end = ev != S_NIL ? need_index(ev, "vector-copy") : (int)VEC_LEN(v);
    if (start > end || (uint32_t)end > VEC_LEN(v))
        lisp_error("vector-copy: index out of range");
    value out = make_vector((uint32_t)(end - start));
    for (int i = start; i < end; i++)
        VEC_SET(out, (uint32_t)(i - start), VEC_REF(v, i));
    return out;
}

static value prim_vector_append(value args)
{
    size_t total = 0;
    for (value a = args; a != S_NIL; a = CDR(a)) {
        value v = need_vector(CAR(a), "vector-append");
        total += VEC_LEN(v);
    }
    value out = make_vector((uint32_t)total);
    size_t i = 0;
    for (value a = args; a != S_NIL; a = CDR(a)) {
        value v = CAR(a);
        for (uint32_t j = 0; j < VEC_LEN(v); j++)
            VEC_SET(out, (uint32_t)i++, VEC_REF(v, j));
    }
    return out;
}

static value prim_make_bytevector(value args)
{
    int k = need_index(ARG(0), "make-bytevector");
    int fill = CDR(args) != S_NIL ? (int)need_exact(CAR(CDR(args)), "make-bytevector") : 0;
    value v = make_bytevector((uint32_t)k);
    memset(BV_BYTES(v), fill & 0xFF, (size_t)k);
    return v;
}

static value prim_bytevector(value args)
{
    int n = lisp_list_length(args);
    if (n < 0)
        lisp_error("bytevector: expected a list");
    value v = make_bytevector((uint32_t)n);
    int i = 0;
    for (value a = args; a != S_NIL; a = CDR(a)) {
        int64_t b = need_exact(CAR(a), "bytevector");
        if (b < 0 || b > 255)
            lisp_error("bytevector: element out of range");
        BV_BYTES(v)[i++] = (uint8_t)b;
    }
    return v;
}

static value prim_bytevector_length(value args)
{
    return FIXNUM((int)BV_LEN(need_bytevector(ARG(0), "bytevector-length")));
}

static value prim_bytevector_u8_ref(value args)
{
    value v = need_bytevector(ARG(0), "bytevector-u8-ref");
    int i = need_index(ARG(1), "bytevector-u8-ref");
    if ((uint32_t)i >= BV_LEN(v))
        lisp_error("bytevector-u8-ref: index out of range");
    return FIXNUM(BV_BYTES(v)[i]);
}

static value prim_bytevector_u8_set(value args)
{
    value v = need_bytevector(ARG(0), "bytevector-u8-set!");
    int i = need_index(ARG(1), "bytevector-u8-set!");
    if ((uint32_t)i >= BV_LEN(v))
        lisp_error("bytevector-u8-set!: index out of range");
    int64_t b = need_exact(ARG(2), "bytevector-u8-set!");
    if (b < 0 || b > 255)
        lisp_error("bytevector-u8-set!: value out of range");
    BV_BYTES(v)[i] = (uint8_t)b;
    return S_VOID;
}

static value prim_bytevector_copy(value args)
{
    value v = need_bytevector(ARG(0), "bytevector-copy");
    value sv = nth_or_nil(args, 1), ev = nth_or_nil(args, 2);
    int start = sv != S_NIL ? need_index(sv, "bytevector-copy") : 0;
    int end = ev != S_NIL ? need_index(ev, "bytevector-copy") : (int)BV_LEN(v);
    if (start > end || (uint32_t)end > BV_LEN(v))
        lisp_error("bytevector-copy: index out of range");
    value out = make_bytevector((uint32_t)(end - start));
    memcpy(BV_BYTES(out), BV_BYTES(v) + start, (size_t)(end - start));
    return out;
}

static value prim_bytevector_append(value args)
{
    size_t total = 0;
    for (value a = args; a != S_NIL; a = CDR(a))
        total += BV_LEN(need_bytevector(CAR(a), "bytevector-append"));
    value out = make_bytevector((uint32_t)total);
    size_t i = 0;
    for (value a = args; a != S_NIL; a = CDR(a)) {
        value v = CAR(a);
        memcpy(BV_BYTES(out) + i, BV_BYTES(v), BV_LEN(v));
        i += BV_LEN(v);
    }
    return out;
}

static value prim_utf8_to_string(value args)
{
    value v = need_bytevector(ARG(0), "utf8->string");
    return make_string((const char *)BV_BYTES(v), BV_LEN(v));
}

static value prim_string_to_utf8(value args)
{
    value s = need_string(ARG(0), "string->utf8");
    value v = make_bytevector(STR_LEN(s));
    memcpy(BV_BYTES(v), STR_BYTES(s), STR_LEN(s));
    return v;
}

static value prim_string_to_vector(value args)
{
    value s = need_string(ARG(0), "string->vector");
    value v = make_vector(STR_LEN(s));
    for (uint32_t i = 0; i < STR_LEN(s); i++)
        VEC_SET(v, i, CHAR((unsigned char)STR_BYTES(s)[i]));
    return v;
}

static value prim_vector_to_string(value args)
{
    value v = need_vector(ARG(0), "vector->string");
    value out = lisp_alloc(T_STRING, 1 + (uint32_t)((VEC_LEN(v) + sizeof(value) - 1) / sizeof(value)));
    VPAY(out)[0] = (value)VEC_LEN(v);
    for (uint32_t i = 0; i < VEC_LEN(v); i++) {
        value c = VEC_REF(v, i);
        if (!IS_CHAR(c))
            lisp_error("vector->string: expected characters");
        STR_BYTES(out)[i] = (char)CHAR_VAL(c);
    }
    return out;
}

/* ------------------------------------------------------------------ */
/* Higher-order helpers                                                */
/* ------------------------------------------------------------------ */

static value prim_map(value args)
{
    value proc = ARG(0);
    value lists = CDR(args);
    if (lists == S_NIL)
        lisp_error("map: expected at least one list");
    value cursors[8];
    int nlists = 0;
    for (value l = lists; l != S_NIL && nlists < 8; l = CDR(l))
        cursors[nlists++] = CAR(l);

    value head = S_NIL, tail = S_NIL;
    for (;;) {
        value av[8];
        int any = 0;
        for (int i = 0; i < nlists; i++) {
            if (cursors[i] != S_NIL) {
                if (!is_pair(cursors[i]))
                    lisp_error("map: expected proper lists");
                av[i] = CAR(cursors[i]);
                cursors[i] = CDR(cursors[i]);
                any = 1;
            } else {
                av[i] = S_UNDEF;
            }
        }
        if (!any)
            break;
        for (int i = 0; i < nlists; i++)
            if (av[i] == S_UNDEF) {
                any = 0;
                break;
            }
        if (!any)
            break;
        value r = lisp_apply_argv(proc, nlists, av);
        value cell = cons(r, S_NIL);
        if (tail == S_NIL) head = cell; else SET_CDR(tail, cell);
        tail = cell;
    }
    return head;
}

static value prim_for_each(value args)
{
    value proc = ARG(0);
    value lists = CDR(args);
    if (lists == S_NIL)
        lisp_error("for-each: expected at least one list");
    value cursors[8];
    int nlists = 0;
    for (value l = lists; l != S_NIL && nlists < 8; l = CDR(l))
        cursors[nlists++] = CAR(l);

    for (;;) {
        value av[8];
        int any = 0;
        for (int i = 0; i < nlists; i++) {
            if (cursors[i] != S_NIL) {
                if (!is_pair(cursors[i]))
                    lisp_error("for-each: expected proper lists");
                av[i] = CAR(cursors[i]);
                cursors[i] = CDR(cursors[i]);
                any = 1;
            } else {
                av[i] = S_UNDEF;
            }
        }
        if (!any)
            break;
        for (int i = 0; i < nlists; i++)
            if (av[i] == S_UNDEF) {
                any = 0;
                break;
            }
        if (!any)
            break;
        lisp_apply_argv(proc, nlists, av);
    }
    return S_VOID;
}

static value prim_gensym(value args)
{
    char buf[24];
    snprintf(buf, sizeof(buf), "%%g%lu", (unsigned long)L.gensym_counter++);
    return lisp_intern(buf);
}

static value prim_gc(value args)
{
    (void)args;
    lisp_gc();
    return S_VOID;
}

/* ------------------------------------------------------------------ */
/* Registration                                                        */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* R7RS extras                                                         */
/* ------------------------------------------------------------------ */

static value values2(value a, value b)
{
    value v = lisp_alloc(T_VALUES, 3);
    VPAY(v)[0] = 2;
    VPAY(v)[1] = a;
    VPAY(v)[2] = b;
    return v;
}

static value prim_square(value args)
{
    value v = need_number(ARG(0), "square");
    if (is_exact(v)) {
        int64_t x = need_exact(v, "square");
        int64_t r;
        if (!mul_ovf(x, x, &r))
            return make_integer(r);
    }
    double d = num_to_double(v);
    return make_flonum(d * d);
}

static value prim_make_list(value args)
{
    int k = need_index(ARG(0), "make-list");
    value fill = CDR(args) != S_NIL ? CAR(CDR(args)) : S_FALSE;
    value head = S_NIL;
    for (int i = 0; i < k; i++)
        head = cons(fill, head);
    return head;
}

static value prim_list_set(value args)
{
    value l = ARG(0);
    int k = need_index(ARG(1), "list-set!");
    while (k-- > 0) {
        if (!is_pair(l))
            lisp_error("list-set!: index out of range");
        l = CDR(l);
    }
    if (!is_pair(l))
        lisp_error("list-set!: index out of range");
    CAR(l) = ARG(2);
    return S_VOID;
}

static value prim_vector_copy_bang(value args)
{
    value to = need_vector(ARG(0), "vector-copy!");
    int at = need_index(ARG(1), "vector-copy!");
    value from = need_vector(ARG(2), "vector-copy!");
    value sv = nth_or_nil(args, 3), ev = nth_or_nil(args, 4);
    int start = sv != S_NIL ? need_index(sv, "vector-copy!") : 0;
    int end = ev != S_NIL ? need_index(ev, "vector-copy!") : (int)VEC_LEN(from);
    if (start > end || (uint32_t)end > VEC_LEN(from) ||
        (uint32_t)at + (uint32_t)(end - start) > VEC_LEN(to))
        lisp_error("vector-copy!: index out of range");
    if (end > start)
        memmove(&VPAY(to)[1 + at], &VPAY(from)[1 + start],
                (size_t)(end - start) * sizeof(value));
    return S_VOID;
}

static value prim_string_copy_bang(value args)
{
    value to = need_string(ARG(0), "string-copy!");
    int at = need_index(ARG(1), "string-copy!");
    value from = need_string(ARG(2), "string-copy!");
    value sv = nth_or_nil(args, 3), ev = nth_or_nil(args, 4);
    int start = sv != S_NIL ? need_index(sv, "string-copy!") : 0;
    int end = ev != S_NIL ? need_index(ev, "string-copy!") : (int)STR_LEN(from);
    if (start > end || (uint32_t)end > STR_LEN(from) ||
        (uint32_t)at + (uint32_t)(end - start) > STR_LEN(to))
        lisp_error("string-copy!: index out of range");
    if (end > start)
        memmove(STR_BYTES(to) + at, STR_BYTES(from) + start,
                (size_t)(end - start));
    return S_VOID;
}

static value prim_bytevector_copy_bang(value args)
{
    value to = need_bytevector(ARG(0), "bytevector-copy!");
    int at = need_index(ARG(1), "bytevector-copy!");
    value from = need_bytevector(ARG(2), "bytevector-copy!");
    value sv = nth_or_nil(args, 3), ev = nth_or_nil(args, 4);
    int start = sv != S_NIL ? need_index(sv, "bytevector-copy!") : 0;
    int end = ev != S_NIL ? need_index(ev, "bytevector-copy!") : (int)BV_LEN(from);
    if (start > end || (uint32_t)end > BV_LEN(from) ||
        (uint32_t)at + (uint32_t)(end - start) > BV_LEN(to))
        lisp_error("bytevector-copy!: index out of range");
    if (end > start)
        memmove(BV_BYTES(to) + at, BV_BYTES(from) + start,
                (size_t)(end - start));
    return S_VOID;
}

static value prim_digit_value(value args)
{
    value c = ARG(0);
    if (!IS_CHAR(c))
        lisp_error("digit-value: expected a character");
    int ch = CHAR_VAL(c);
    if (ch >= '0' && ch <= '9')
        return FIXNUM(ch - '0');
    return S_FALSE;
}

static value prim_char_foldcase(value args)
{
    value c = ARG(0);
    if (!IS_CHAR(c))
        lisp_error("char-foldcase: expected a character");
    return CHAR(tolower(CHAR_VAL(c)));
}

static value prim_string_foldcase(value args)
{
    value s = need_string(ARG(0), "string-foldcase");
    value out = make_string(STR_BYTES(s), STR_LEN(s));
    char *p = STR_BYTES(out);
    for (uint32_t i = 0; i < STR_LEN(out); i++)
        p[i] = (char)tolower((unsigned char)p[i]);
    return out;
}

static value prim_floor_quotient(value args)
{
    int32_t a = need_i32(ARG(0), "floor-quotient");
    int32_t b = need_i32(ARG(1), "floor-quotient");
    if (b == 0)
        lisp_error("floor-quotient: division by zero");
    if (a == INT32_MIN && b == -1)
        return make_integer(2147483648LL);
    int32_t q = a / b;
    if (a % b != 0 && ((a < 0) != (b < 0)))
        q--;
    return make_integer(q);
}

static value prim_floor_remainder(value args)
{
    int32_t a = need_i32(ARG(0), "floor-remainder");
    int32_t b = need_i32(ARG(1), "floor-remainder");
    if (b == 0)
        lisp_error("floor-remainder: division by zero");
    if (a == INT32_MIN && b == -1)
        return make_integer(0);
    int32_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0)))
        r += b;
    return make_integer(r);
}

static value prim_floor_div(value args)
{
    int32_t a = need_i32(ARG(0), "floor/");
    int32_t b = need_i32(ARG(1), "floor/");
    if (b == 0)
        lisp_error("floor/: division by zero");
    if (a == INT32_MIN && b == -1)
        return values2(make_integer(2147483648LL), make_integer(0));
    int32_t q = a / b;
    int32_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) {
        q--;
        r += b;
    }
    return values2(make_integer(q), make_integer(r));
}

static value prim_truncate_div(value args)
{
    int32_t a = need_i32(ARG(0), "truncate/");
    int32_t b = need_i32(ARG(1), "truncate/");
    if (b == 0)
        lisp_error("truncate/: division by zero");
    if (a == INT32_MIN && b == -1)
        return values2(make_integer(2147483648LL), make_integer(0));
    return values2(make_integer(a / b), make_integer(a % b));
}

static value prim_exact_integer_sqrt(value args)
{
    int64_t n = need_exact(ARG(0), "exact-integer-sqrt");
    if (n < 0)
        lisp_error("exact-integer-sqrt: expected a non-negative integer");
    int64_t s = (int64_t)sqrt((double)n);
    while (s * s > n) s--;
    while ((s + 1) * (s + 1) <= n) s++;
    return values2(make_integer(s), make_integer(n - s * s));
}

static value prim_exp(value args)
{
    return make_flonum(exp(num_to_double(need_number(ARG(0), "exp"))));
}

static value prim_log(value args)
{
    double x = num_to_double(need_number(ARG(0), "log"));
    if (CDR(args) != S_NIL)
        return make_flonum(log(x) / log(num_to_double(need_number(CAR(CDR(args)), "log"))));
    return make_flonum(log(x));
}

static value prim_sin(value args)
{
    return make_flonum(sin(num_to_double(need_number(ARG(0), "sin"))));
}

static value prim_cos(value args)
{
    return make_flonum(cos(num_to_double(need_number(ARG(0), "cos"))));
}

static value prim_tan(value args)
{
    return make_flonum(tan(num_to_double(need_number(ARG(0), "tan"))));
}

static value prim_asin(value args)
{
    return make_flonum(asin(num_to_double(need_number(ARG(0), "asin"))));
}

static value prim_acos(value args)
{
    return make_flonum(acos(num_to_double(need_number(ARG(0), "acos"))));
}

static value prim_atan(value args)
{
    double y = num_to_double(need_number(ARG(0), "atan"));
    if (CDR(args) != S_NIL)
        return make_flonum(atan2(y, num_to_double(need_number(CAR(CDR(args)), "atan"))));
    return make_flonum(atan(y));
}

static value prim_nan_p(value args)
{
    value v = need_number(ARG(0), "nan?");
    return (!is_exact(v) && isnan(num_to_double(v))) ? S_TRUE : S_FALSE;
}

static value prim_infinite_p(value args)
{
    value v = need_number(ARG(0), "infinite?");
    return (!is_exact(v) && isinf(num_to_double(v))) ? S_TRUE : S_FALSE;
}

static value prim_finite_p(value args)
{
    value v = need_number(ARG(0), "finite?");
    if (is_exact(v))
        return S_TRUE;
    return isfinite(num_to_double(v)) ? S_TRUE : S_FALSE;
}

static value prim_features(value args)
{
    (void)args;
    value l = S_NIL;
    l = cons(lisp_intern("ieee-float"), l);
    l = cons(lisp_intern("r7rs"), l);
    l = cons(lisp_intern("lisp8266"), l);
#ifndef LISP_NATIVE
    l = cons(lisp_intern("esp8266"), l);
    l = cons(lisp_intern("freertos"), l);
#endif
    return l;
}

static value prim_interaction_environment(value args)
{
    (void)args;
    return S_NIL; /* the global environment */
}

static value prim_environment(value args)
{
    (void)args;
    return S_NIL;
}

static value prim_exit(value args)
{
    int code = 0;
    if (args != S_NIL) {
        value v = CAR(args);
        if (IS_FIXNUM(v))
            code = (int)FIXNUM_VAL(v);
        else if (v == S_FALSE)
            code = 1;
    }
    lisp_plat_exit(code);
}

static const LispPrim core_prims[] LISP_FLASH = {
    { "eq?", prim_eq, 2, 2 },
    { "eqv?", prim_eqv, 2, 2 },
    { "equal?", prim_equal, 2, 2 },
    { "not", prim_not, 1, 1 },
    { "boolean?", prim_boolean_p, 1, 1 },
    { "boolean=?", prim_boolean_eq, 1, -1 },
    { "procedure?", prim_procedure_p, 1, 1 },
    { "pair?", prim_pair_p, 1, 1 },
    { "null?", prim_null_p, 1, 1 },
    { "list?", prim_list_p, 1, 1 },
    { "symbol?", prim_symbol_p, 1, 1 },
    { "string?", prim_string_p, 1, 1 },
    { "char?", prim_char_p, 1, 1 },
    { "number?", prim_number_p, 1, 1 },
    { "integer?", prim_integer_p, 1, 1 },
    { "exact?", prim_exact_p, 1, 1 },
    { "inexact?", prim_inexact_p, 1, 1 },
    { "vector?", prim_vector_p, 1, 1 },
    { "bytevector?", prim_bytevector_p, 1, 1 },
    { "void?", prim_void_p, 1, 1 },
    { "void", prim_void, 0, 0 },

    { "cons", prim_cons, 2, 2 },
    { "car", prim_car, 1, 1 },
    { "cdr", prim_cdr, 1, 1 },
    { "set-car!", prim_set_car, 2, 2 },
    { "set-cdr!", prim_set_cdr, 2, 2 },
    { "list", prim_list, 0, -1 },
    { "length", prim_length, 1, 1 },
    { "append", prim_append, 0, -1 },
    { "reverse", prim_reverse, 1, 1 },
    { "list-tail", prim_list_tail, 2, 2 },
    { "list-ref", prim_list_ref, 2, 2 },
    { "list-copy", prim_list_copy, 1, 1 },
    { "memq", prim_memq, 2, 2 },
    { "memv", prim_memv, 2, 2 },
    { "member", prim_member, 2, 2 },
    { "assq", prim_assq, 2, 2 },
    { "assv", prim_assv, 2, 2 },
    { "assoc", prim_assoc, 2, 2 },

    { "+", prim_add, 0, -1 },
    { "-", prim_sub, 1, -1 },
    { "*", prim_mul, 0, -1 },
    { "/", prim_div, 1, -1 },
    { "quotient", prim_quotient, 2, 2 },
    { "remainder", prim_remainder, 2, 2 },
    { "modulo", prim_modulo, 2, 2 },
    { "=", prim_num_eq, 1, -1 },
    { "<", prim_lt, 1, -1 },
    { ">", prim_gt, 1, -1 },
    { "<=", prim_le, 1, -1 },
    { ">=", prim_ge, 1, -1 },
    { "abs", prim_abs, 1, 1 },
    { "min", prim_min, 1, -1 },
    { "max", prim_max, 1, -1 },
    { "zero?", prim_zero_p, 1, 1 },
    { "positive?", prim_positive_p, 1, 1 },
    { "negative?", prim_negative_p, 1, 1 },
    { "odd?", prim_odd_p, 1, 1 },
    { "even?", prim_even_p, 1, 1 },
    { "exact->inexact", prim_exact_to_inexact, 1, 1 },
    { "inexact->exact", prim_inexact_to_exact, 1, 1 },
    { "exact", prim_exact, 1, 1 },
    { "inexact", prim_inexact, 1, 1 },
    { "floor", prim_floor, 1, 1 },
    { "ceiling", prim_ceiling, 1, 1 },
    { "truncate", prim_truncate, 1, 1 },
    { "round", prim_round, 1, 1 },
    { "sqrt", prim_sqrt, 1, 1 },
    { "expt", prim_expt, 2, 2 },
    { "bitwise-and", prim_bitand, 1, -1 },
    { "bitwise-ior", prim_bitor, 1, -1 },
    { "bitwise-xor", prim_bitxor, 1, -1 },
    { "bitwise-not", prim_bitnot, 1, 1 },
    { "arithmetic-shift", prim_arithmetic_shift, 2, 2 },
    { "number->string", prim_number_to_string, 1, 2 },
    { "string->number", prim_string_to_number, 1, 2 },

    { "char->integer", prim_char_to_integer, 1, 1 },
    { "integer->char", prim_integer_to_char, 1, 1 },
    { "char=?", prim_char_eq, 1, -1 },
    { "char<?", prim_char_lt, 1, -1 },
    { "char>?", prim_char_gt, 1, -1 },
    { "char<=?", prim_char_le, 1, -1 },
    { "char>=?", prim_char_ge, 1, -1 },
    { "char-upcase", prim_char_upcase, 1, 1 },
    { "char-downcase", prim_char_downcase, 1, 1 },
    { "char-alphabetic?", prim_char_alphabetic_p, 1, 1 },
    { "char-numeric?", prim_char_numeric_p, 1, 1 },
    { "char-whitespace?", prim_char_whitespace_p, 1, 1 },
    { "char-upper-case?", prim_char_upper_case_p, 1, 1 },
    { "char-lower-case?", prim_char_lower_case_p, 1, 1 },

    { "make-string", prim_make_string, 1, 2 },
    { "string", prim_string, 0, -1 },
    { "string-length", prim_string_length, 1, 1 },
    { "string-ref", prim_string_ref, 2, 2 },
    { "string-set!", prim_string_set, 3, 3 },
    { "string=?", prim_string_eq, 1, -1 },
    { "string<?", prim_string_lt, 1, -1 },
    { "string>?", prim_string_gt, 1, -1 },
    { "string<=?", prim_string_le, 1, -1 },
    { "string>=?", prim_string_ge, 1, -1 },
    { "substring", prim_substring, 2, 3 },
    { "string-append", prim_string_append, 0, -1 },
    { "string->list", prim_string_to_list, 1, 1 },
    { "list->string", prim_list_to_string, 1, 1 },
    { "string-copy", prim_string_copy, 1, 3 },
    { "string-fill!", prim_string_fill, 2, 2 },
    { "string-upcase", prim_string_upcase, 1, 1 },
    { "string-downcase", prim_string_downcase, 1, 1 },
    { "string->symbol", prim_string_to_symbol, 1, 1 },
    { "symbol->string", prim_symbol_to_string, 1, 1 },
    { "symbol=?", prim_symbol_eq, 2, 2 },

    { "make-vector", prim_make_vector, 1, 2 },
    { "vector", prim_vector, 0, -1 },
    { "vector-length", prim_vector_length, 1, 1 },
    { "vector-ref", prim_vector_ref, 2, 2 },
    { "vector-set!", prim_vector_set, 3, 3 },
    { "vector->list", prim_vector_to_list, 1, 1 },
    { "list->vector", prim_list_to_vector, 1, 1 },
    { "vector-fill!", prim_vector_fill, 2, 2 },
    { "vector-copy", prim_vector_copy, 1, 3 },
    { "vector-append", prim_vector_append, 0, -1 },

    { "make-bytevector", prim_make_bytevector, 1, 2 },
    { "bytevector", prim_bytevector, 0, -1 },
    { "bytevector-length", prim_bytevector_length, 1, 1 },
    { "bytevector-u8-ref", prim_bytevector_u8_ref, 2, 2 },
    { "bytevector-u8-set!", prim_bytevector_u8_set, 3, 3 },
    { "bytevector-copy", prim_bytevector_copy, 1, 3 },
    { "bytevector-append", prim_bytevector_append, 0, -1 },
    { "utf8->string", prim_utf8_to_string, 1, 1 },
    { "string->utf8", prim_string_to_utf8, 1, 1 },
    { "string->vector", prim_string_to_vector, 1, 1 },
    { "vector->string", prim_vector_to_string, 1, 1 },

    { "map", prim_map, 2, -1 },
    { "for-each", prim_for_each, 2, -1 },
    { "gensym", prim_gensym, 0, 0 },
    { "gc", prim_gc, 0, 0 },

    { "square", prim_square, 1, 1 },
    { "make-list", prim_make_list, 1, 2 },
    { "list-set!", prim_list_set, 3, 3 },
    { "vector-copy!", prim_vector_copy_bang, 3, 5 },
    { "string-copy!", prim_string_copy_bang, 3, 5 },
    { "bytevector-copy!", prim_bytevector_copy_bang, 3, 5 },
    { "digit-value", prim_digit_value, 1, 1 },
    { "char-foldcase", prim_char_foldcase, 1, 1 },
    { "string-foldcase", prim_string_foldcase, 1, 1 },
    { "floor-quotient", prim_floor_quotient, 2, 2 },
    { "floor-remainder", prim_floor_remainder, 2, 2 },
    { "floor/", prim_floor_div, 2, 2 },
    { "truncate-quotient", prim_quotient, 2, 2 },
    { "truncate-remainder", prim_remainder, 2, 2 },
    { "truncate/", prim_truncate_div, 2, 2 },
    { "exact-integer-sqrt", prim_exact_integer_sqrt, 1, 1 },
    { "exp", prim_exp, 1, 1 },
    { "log", prim_log, 1, 2 },
    { "sin", prim_sin, 1, 1 },
    { "cos", prim_cos, 1, 1 },
    { "tan", prim_tan, 1, 1 },
    { "asin", prim_asin, 1, 1 },
    { "acos", prim_acos, 1, 1 },
    { "atan", prim_atan, 1, 2 },
    { "nan?", prim_nan_p, 1, 1 },
    { "infinite?", prim_infinite_p, 1, 1 },
    { "finite?", prim_finite_p, 1, 1 },
    { "features", prim_features, 0, 0 },
    { "interaction-environment", prim_interaction_environment, 0, 0 },
    { "environment", prim_environment, 0, -1 },
    { "exit", prim_exit, 0, 1 },
    { "emergency-exit", prim_exit, 0, 1 },
};

void lisp_core_init(void)
{
    lisp_define_prims(core_prims, sizeof(core_prims) / sizeof(core_prims[0]));
}
