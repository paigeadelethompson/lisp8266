/*
 * prim_num.c - optional numeric procedures.
 *
 * Contents are gated by src/lisp/features.h:
 *   LISP_FEATURE_EXACT_DIVISION  gcd, lcm
 *   LISP_FEATURE_RATIONALIZE     numerator, denominator, rationalize
 *   LISP_FEATURE_COMPLEX         complex accessors for reals (or stubs)
 */
#include <math.h>
#include <string.h>

#include "lisp/lisp.h"
#include "lisp/features.h"

#define ARG(i) lisp_arg(args, i)

static int num_is_number(value v)
{
    return IS_FIXNUM(v) ||
           (IS_PTR(v) && (VTYPE(v) == T_INTEGER || VTYPE(v) == T_FLONUM));
}

static __attribute__((unused)) int num_is_exact(value v)
{
    return IS_FIXNUM(v) || (IS_PTR(v) && VTYPE(v) == T_INTEGER);
}

static __attribute__((unused)) value need_num(value v, const char *who)
{
    if (!num_is_number(v))
        lisp_error("%s: expected a number", who);
    return v;
}

static __attribute__((unused)) double num_double(value v)
{
    if (IS_FIXNUM(v))
        return (double)FIXNUM_VAL(v);
    if (IS_PTR(v) && VTYPE(v) == T_INTEGER)
        return (double)INT_VAL(v);
    return flonum_get(v);
}

static __attribute__((unused)) int64_t need_int64(value v, const char *who)
{
    if (IS_FIXNUM(v))
        return (int64_t)FIXNUM_VAL(v);
    if (IS_PTR(v) && VTYPE(v) == T_INTEGER)
        return (int64_t)INT_VAL(v);
    if (IS_PTR(v) && VTYPE(v) == T_FLONUM) {
        double d = flonum_get(v);
        if (d == floor(d) && !isinf(d) && !isnan(d))
            return (int64_t)d;
    }
    lisp_error("%s: expected an integer", who);
}

#if LISP_FEATURE_EXACT_DIVISION

/* 32-bit arithmetic on purpose: 64-bit division pulls libgcc helpers
 * (__divdi3/__moddi3) whose code lands in IRAM. */
static uint32_t mag32(int32_t v)
{
    return v < 0 ? (uint32_t)(-(int64_t)v) : (uint32_t)v;
}

static int32_t need_i32_num(value v, const char *who)
{
    if (IS_FIXNUM(v))
        return (int32_t)FIXNUM_VAL(v);
    if (IS_PTR(v) && VTYPE(v) == T_INTEGER)
        return INT_VAL(v);
    lisp_error("%s: expected an integer", who);
}

static uint32_t ugcd(uint32_t a, uint32_t b)
{
    while (b) {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

static value prim_gcd(value args)
{
    uint32_t acc = 0;
    for (value a = args; a != S_NIL; a = CDR(a))
        acc = ugcd(acc, mag32(need_i32_num(CAR(a), "gcd")));
    return make_integer((int64_t)acc);
}

static value prim_lcm(value args)
{
    uint32_t acc = 1;
    for (value a = args; a != S_NIL; a = CDR(a)) {
        uint32_t n = mag32(need_i32_num(CAR(a), "lcm"));
        if (n == 0)
            return make_integer(0);
        acc = acc / ugcd(acc, n) * n;
    }
    return make_integer((int64_t)acc);
}

#endif /* LISP_FEATURE_EXACT_DIVISION */

#if LISP_FEATURE_RATIONALIZE

static value prim_numerator(value args)
{
    value v = need_num(ARG(0), "numerator");
    need_int64(v, "numerator");
    return v;
}

static value prim_denominator(value args)
{
    value v = need_num(ARG(0), "denominator");
    need_int64(v, "denominator");
    return (IS_PTR(v) && VTYPE(v) == T_FLONUM) ? make_flonum(1.0)
                                               : make_integer(1);
}

/* Simplest rational in (lo, hi), by the classic continued-fraction
 * recursion. */
static double simplest_between(double lo, double hi, int depth)
{
    if (depth > 60 || !(hi > lo))
        return lo;
    if (lo < 0 && hi > 0)
        return 0;
    if (hi <= 0)
        return -simplest_between(-hi, -lo, depth + 1);
    double flo = floor(lo), fhi = floor(hi);
    if (flo == lo)
        return lo;
    if (flo == fhi) {
        double inner = simplest_between(1.0 / (hi - fhi), 1.0 / (lo - flo),
                                        depth + 1);
        return flo + (inner != 0.0 ? 1.0 / inner : 0.0);
    }
    return flo + 1;
}

static value prim_rationalize(value args)
{
    value x = need_num(ARG(0), "rationalize");
    value e = need_num(ARG(1), "rationalize");
    if (num_is_exact(x) && num_is_exact(e))
        return x; /* exact rationals other than integers are not representable */
    double xd = num_double(x);
    double ed = fabs(num_double(e));
    return make_flonum(simplest_between(xd - ed, xd + ed, 0));
}

#endif /* LISP_FEATURE_RATIONALIZE */

#if LISP_FEATURE_COMPLEX

static value prim_real_part(value args)
{
    return need_num(ARG(0), "real-part");
}

static value prim_imag_part(value args)
{
    value v = need_num(ARG(0), "imag-part");
    return num_is_exact(v) ? make_integer(0) : make_flonum(0.0);
}

static value prim_angle(value args)
{
    value v = need_num(ARG(0), "angle");
    double d = num_double(v);
    if (!(d < 0))
        return num_is_exact(v) ? make_integer(0) : make_flonum(0.0);
    return make_flonum(3.14159265358979323846);
}

static value prim_magnitude(value args)
{
    value v = need_num(ARG(0), "magnitude");
    if (IS_FIXNUM(v)) {
        intptr_t n = FIXNUM_VAL(v);
        return FIXNUM(n < 0 ? -n : n);
    }
    if (IS_PTR(v) && VTYPE(v) == T_INTEGER) {
        int64_t n = (int64_t)INT_VAL(v);
        return make_integer(n < 0 ? -n : n);
    }
    return make_flonum(fabs(flonum_get(v)));
}

static int is_zero_number(value v)
{
    return num_double(v) == 0.0;
}

static value prim_make_rectangular(value args)
{
    value re = need_num(ARG(0), "make-rectangular");
    value im = need_num(ARG(1), "make-rectangular");
    if (!is_zero_number(im))
        lisp_error("make-rectangular: complex numbers are not supported");
    return re;
}

static value prim_make_polar(value args)
{
    value mag = need_num(ARG(0), "make-polar");
    value ang = need_num(ARG(1), "make-polar");
    if (!is_zero_number(ang))
        lisp_error("make-polar: complex numbers are not supported");
    return mag;
}

#else /* !LISP_FEATURE_COMPLEX: the names exist but raise a clear error */

static value prim_make_rectangular(value args)
{
    (void)args;
    lisp_error("make-rectangular: complex numbers are not supported");
}

static value prim_make_polar(value args)
{
    (void)args;
    lisp_error("make-polar: complex numbers are not supported");
}

static value prim_real_part(value args)
{
    (void)args;
    lisp_error("real-part: complex numbers are not supported");
}

static value prim_imag_part(value args)
{
    (void)args;
    lisp_error("imag-part: complex numbers are not supported");
}

static value prim_magnitude(value args)
{
    (void)args;
    lisp_error("magnitude: complex numbers are not supported");
}

static value prim_angle(value args)
{
    (void)args;
    lisp_error("angle: complex numbers are not supported");
}

#endif /* LISP_FEATURE_COMPLEX */

static const LispPrim num_prims[] LISP_FLASH = {
#if LISP_FEATURE_EXACT_DIVISION
    { "gcd", prim_gcd, 0, -1 },
    { "lcm", prim_lcm, 0, -1 },
#endif
#if LISP_FEATURE_RATIONALIZE
    { "numerator", prim_numerator, 1, 1 },
    { "denominator", prim_denominator, 1, 1 },
    { "rationalize", prim_rationalize, 2, 2 },
#endif
    { "real-part", prim_real_part, 1, 1 },
    { "imag-part", prim_imag_part, 1, 1 },
    { "magnitude", prim_magnitude, 1, 1 },
    { "angle", prim_angle, 1, 1 },
    { "make-rectangular", prim_make_rectangular, 2, 2 },
    { "make-polar", prim_make_polar, 2, 2 },
};

void lisp_num_init(void)
{
    lisp_define_prims(num_prims, sizeof(num_prims) / sizeof(num_prims[0]));
}
