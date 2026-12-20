/*
 * lisp.c - runtime context, heap allocator and object constructors.
 */
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#include "lisp/lisp.h"

Lisp L;
value lisp_syms[K_COUNT];

#define NO_BLOCK ((value)0xFFFFFFFFu)

static const char *const well_known_names[K_COUNT] LISP_FLASH = {
    "quote", "if", "lambda", "define", "set!", "begin",
    "let", "let*", "letrec", "cond", "case", "and", "or",
    "when", "unless", "do", "quasiquote", "unquote", "unquote-splicing",
    "define-macro", "guard", "else", "=>", "delay", "force",
    "define-syntax", "letrec*"
};

/* ------------------------------------------------------------------ */
/* Free lists                                                          */
/* ------------------------------------------------------------------ */

static uint32_t size_class(uint32_t words)
{
    return words <= LISP_SMALL_MAX ? words - 2 : LISP_FREE_CLASSES - 1;
}

static void free_list_push(uint32_t off, uint32_t words)
{
    uint32_t cls = size_class(words);
    L.heap[off] = (value)MK_HDR(T_FREE, words);
    L.heap[off + 1] = L.free_lists[cls];
    L.free_lists[cls] = (value)off;
}

static uint32_t free_list_pop(uint32_t cls)
{
    value off = L.free_lists[cls];
    if (off == NO_BLOCK)
        return NO_BLOCK;
    L.free_lists[cls] = L.heap[off + 1];
    return (uint32_t)off;
}

/*
 * Find a free block of at least *needp words.  On success returns the block
 * offset and stores the final block size in *needp (which can only grow, when
 * a one-word remainder would be unusable).
 */
static uint32_t alloc_block(uint32_t *needp)
{
    uint32_t need = *needp;
    uint32_t cls = size_class(need);

    if (cls < LISP_FREE_CLASSES - 1) {
        for (uint32_t c = cls; c < LISP_FREE_CLASSES - 1; c++) {
            uint32_t off = free_list_pop(c);
            if (off != NO_BLOCK) {
                uint32_t words = c + 2;
                uint32_t rem = words - need;
                if (rem >= 2) {
                    free_list_push(off + need, rem);
                } else if (rem == 1) {
                    need = words;
                }
                L.free_words -= need;
                *needp = need;
                return off;
            }
        }
    }

    /* first fit in the large list */
    value *link = &L.free_lists[LISP_FREE_CLASSES - 1];
    while (*link != NO_BLOCK) {
        uint32_t off = (uint32_t)*link;
        uint32_t words = HDR_SIZE(L.heap[off]);
        if (words >= need) {
            *link = L.heap[off + 1];
            uint32_t rem = words - need;
            if (rem >= 2) {
                free_list_push(off + need, rem);
            } else {
                need = words;
            }
            L.free_words -= need;
            *needp = need;
            return off;
        }
        link = &L.heap[off + 1];
    }
    return NO_BLOCK;
}

/* Carve a fresh emergency block when memory is plentiful. */
static void replenish_reserve(void)
{
    if (L.reserve != 0 || L.free_words <= LISP_EMERGENCY_WORDS + 32)
        return;
    uint32_t need = LISP_EMERGENCY_WORDS;
    uint32_t off = alloc_block(&need);
    if (off == NO_BLOCK)
        return;
    L.heap[off] = (value)MK_HDR(T_RESERVE, need);
    L.reserve = (value)(uintptr_t)(L.heap + off + 1);
}

value lisp_alloc(uint32_t type, uint32_t fields)
{
    uint32_t need = fields + 1;
    uint32_t off = alloc_block(&need);

    if (off == NO_BLOCK) {
        lisp_gc();
        off = alloc_block(&need);
        if (off == NO_BLOCK) {
            /* Error handling gets one guaranteed contiguous block. */
            if (L.in_error) {
                replenish_reserve();
                if (L.reserve != 0) {
                    value *p = (value *)(uintptr_t)L.reserve - 1;
                    uint32_t words = HDR_SIZE(p[0]);
                    if (words >= need) {
                        uint32_t roff = (uint32_t)(p - L.heap);
                        if (words - need >= 2) {
                            free_list_push(roff + need, words - need);
                            L.free_words += words - need;
                        } else {
                            need = words;
                        }
                        p[0] = (value)MK_HDR(type, need);
                        for (uint32_t i = 1; i < need; i++)
                            p[i] = 0;
                        L.reserve = 0;
                        return (value)(uintptr_t)(p + 1);
                    }
                }
            }
            if (L.oom_error != 0)
                lisp_raise(L.oom_error);
            abort();
        }
    }

    value *p = L.heap + off;
    p[0] = (value)MK_HDR(type, need);
    for (uint32_t i = 1; i < need; i++)
        p[i] = 0;
    return (value)(uintptr_t)(p + 1);
}

/* ------------------------------------------------------------------ */
/* Constructors                                                        */
/* ------------------------------------------------------------------ */

value cons(value a, value b)
{
    value p = lisp_alloc(T_PAIR, 2);
    CAR(p) = a;
    CDR(p) = b;
    return p;
}

value make_string(const char *s, size_t len)
{
    uint32_t words = (uint32_t)((len + sizeof(value) - 1) / sizeof(value));
    value str = lisp_alloc(T_STRING, 1 + words);
    VPAY(str)[0] = (value)len;
    if (len)
        memcpy(&VPAY(str)[1], s, len);
    return str;
}

value make_string_cstr(const char *s)
{
    return make_string(s, strlen(s));
}

value make_symbol_n(const char *s, size_t len)
{
    uint32_t words = (uint32_t)((len + sizeof(value) - 1) / sizeof(value));
    value sym = lisp_alloc(T_SYMBOL, 3 + words);
    SYM_GLOBAL(sym) = S_UNBOUND;
    SYM_NEXT(sym) = S_NIL;
    VPAY(sym)[2] = (value)len;
    if (len)
        memcpy(&VPAY(sym)[3], s, len);
    return sym;
}

static uint32_t string_hash(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    while (n--) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

value lisp_intern_n(const char *s, size_t len)
{
    uint32_t bucket = string_hash(s, len) & (LISP_SYM_BUCKETS - 1);

    for (value sym = L.symbols[bucket]; sym != S_NIL; sym = SYM_NEXT(sym)) {
        if (SYM_NAME_LEN(sym) == len &&
            memcmp(SYM_NAME(sym), s, len) == 0)
            return sym;
    }

    value sym = make_symbol_n(s, len);
    SYM_NEXT(sym) = L.symbols[bucket];
    L.symbols[bucket] = sym;
    return sym;
}

value lisp_intern(const char *s)
{
    return lisp_intern_n(s, strlen(s));
}

value make_vector(uint32_t len)
{
    value v = lisp_alloc(T_VECTOR, 1 + len);
    VPAY(v)[0] = (value)len;
    for (uint32_t i = 0; i < len; i++)
        VEC_SET(v, i, S_FALSE);
    return v;
}

value make_bytevector(uint32_t len)
{
    uint32_t words = (uint32_t)((len + sizeof(value) - 1) / sizeof(value));
    value v = lisp_alloc(T_BYTEVECTOR, 1 + words);
    VPAY(v)[0] = (value)len;
    return v;
}

value make_flonum(double d)
{
    uint32_t words = (uint32_t)((sizeof(double) + sizeof(value) - 1) / sizeof(value));
    value v = lisp_alloc(T_FLONUM, words);
    flonum_set(v, d);
    return v;
}

value make_integer(int64_t n)
{
    if (n >= (int64_t)FIXNUM_MIN && n <= (int64_t)FIXNUM_MAX)
        return FIXNUM((intptr_t)n);
    if (n >= INT32_MIN && n <= INT32_MAX) {
        value v = lisp_alloc(T_INTEGER, 1);
        VPAY(v)[0] = (value)(uint32_t)(int32_t)n;
        return v;
    }
    return make_flonum((double)n);
}

value make_error(value msg, value irritants)
{
    value e = lisp_alloc(T_ERROR, 5);
    ERR_MSG(e) = msg;
    ERR_IRR(e) = irritants;
    ERR_KIND(e) = lisp_intern("error");
    ERR_LOC(e) = L.current_loc != 0 ? L.current_loc : S_FALSE;
    ERR_BT(e) = S_FALSE;
    return e;
}

value make_error_kind(value msg, value irritants, value kind)
{
    value e = lisp_alloc(T_ERROR, 5);
    ERR_MSG(e) = msg;
    ERR_IRR(e) = irritants;
    ERR_KIND(e) = kind;
    ERR_LOC(e) = L.current_loc != 0 ? L.current_loc : S_FALSE;
    ERR_BT(e) = S_FALSE;
    return e;
}

value make_location(value file, int line, int col)
{
    value loc = lisp_alloc(T_LOC, 3);
    LOC_FILE(loc) = file;
    VPAY(loc)[1] = (value)line;
    VPAY(loc)[2] = (value)col;
    return loc;
}

/* ------------------------------------------------------------------ */
/* Hygiene                                                             */
/* ------------------------------------------------------------------ */

value lisp_gensym(const char *prefix)
{
    char buf[40];
    snprintf(buf, sizeof(buf), "%s%lu", prefix,
             (unsigned long)L.gensym_counter++);
    return lisp_intern(buf);
}

value make_alias(value target, value env)
{
    value a = lisp_alloc(T_ALIAS, 2);
    ALIAS_TARGET(a) = target;
    ALIAS_ENV(a) = env;
    return a;
}

value lisp_resolve_id(value id)
{
    /* Follow alias chains (a template identifier may itself have come from
     * another macro's expansion).  The limit guards against cycles. */
    for (int i = 0; i < 16; i++) {
        if (!IS_PTR(id) || VTYPE(id) != T_SYMBOL)
            return id;
        value g = SYM_GLOBAL(id);
        if (!IS_PTR(g) || VTYPE(g) != T_ALIAS)
            return id;
        id = ALIAS_TARGET(g);
    }
    return id;
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

int lisp_list_length(value list)
{
    int n = 0;
    while (list != S_NIL) {
        if (!IS_PTR(list) || VTYPE(list) != T_PAIR)
            return -1;
        list = CDR(list);
        if (++n > 100000)
            return -1; /* cyclic or absurd */
    }
    return n;
}

value lisp_arg(value args, int i)
{
    while (i-- > 0) {
        if (!IS_PTR(args) || VTYPE(args) != T_PAIR)
            lisp_error("missing argument");
        args = CDR(args);
    }
    if (!IS_PTR(args) || VTYPE(args) != T_PAIR)
        lisp_error("missing argument");
    return CAR(args);
}

void lisp_define_prim(const LispPrim *def)
{
    value name = lisp_intern(def->name);
    value prim = lisp_alloc(T_PRIMITIVE, 1);
    VPAY(prim)[0] = (value)(uintptr_t)def;
    SYM_GLOBAL(name) = prim;
}

void lisp_define_prims(const LispPrim *defs, size_t n)
{
    for (size_t i = 0; i < n; i++)
        lisp_define_prim(&defs[i]);
}

void lisp_define_const(const char *name, value v)
{
    value sym = lisp_intern(name);
    SYM_GLOBAL(sym) = v;
}

void lisp_gc_add_root(void *start, size_t bytes)
{
    if (L.nroot_regions >= LISP_MAX_ROOT_REGIONS)
        lisp_error("too many GC root regions");
    L.root_regions[L.nroot_regions].start = start;
    L.root_regions[L.nroot_regions].bytes = bytes;
    L.nroot_regions++;
}

void lisp_set_stack_top(void *p)
{
    L.stack_top = p;
}

/* ------------------------------------------------------------------ */
/* Initialisation                                                      */
/* ------------------------------------------------------------------ */

void lisp_init(void *heap_mem, size_t heap_bytes)
{
    void *saved_stack_top = L.stack_top;
    memset(&L, 0, sizeof(L));
    L.stack_top = saved_stack_top;
    L.heap = (value *)heap_mem;
    L.heap_words = (uint32_t)(heap_bytes / sizeof(value));
    if (L.heap_words < 128)
        lisp_error("Scheme heap too small");

    for (uint32_t i = 0; i < LISP_FREE_CLASSES; i++)
        L.free_lists[i] = NO_BLOCK;
    for (uint32_t i = 0; i < LISP_SYM_BUCKETS; i++)
        L.symbols[i] = S_NIL;

    L.winders = S_NIL;
    L.cur_in = S_NIL;
    L.cur_out = S_NIL;
    L.cur_err = S_NIL;
    L.current_loc = S_FALSE;
    L.eval_max_depth = LISP_MAX_DEPTH;

    if (!L.stack_top) {
        /* best effort anchor: covers frames below this one */
        L.stack_top = (void *)&heap_mem;
    }

    L.mark_cap = L.heap_words / 8;
    if (L.mark_cap < 64)
        L.mark_cap = 64;
    L.mark_stack = (value *)malloc((size_t)L.mark_cap * sizeof(value));
    if (!L.mark_stack)
        L.mark_cap = 0;
    L.mark_bytes = (L.heap_words + 7) / 8;
    L.mark_bits = (uint8_t *)calloc(1, L.mark_bytes);
    if (!L.mark_bits)
        lisp_error("cannot allocate GC mark bitmap");

    free_list_push(0, L.heap_words);
    L.free_words = L.heap_words;

    /* Emergency block: kept out of the free lists so raising and unwinding
     * an error always has memory. */
    L.reserve = lisp_alloc(T_RESERVE, LISP_EMERGENCY_WORDS - 1);

    lisp_gc_add_root(lisp_syms, sizeof(lisp_syms));

    lisp_plat_init();

    for (int i = 0; i < K_COUNT; i++)
        lisp_syms[i] = lisp_intern(well_known_names[i]);

    L.oom_error = make_error(make_string_cstr("out of memory"), S_NIL);

    L.cur_in = make_port(PORT_CONSOLE_IN, 0);
    L.cur_out = make_port(PORT_CONSOLE_OUT, 1);
    L.cur_err = make_port(PORT_CONSOLE_OUT, 1);
}
