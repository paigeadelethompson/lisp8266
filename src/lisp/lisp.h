/*
 * lisp.h - core types and API for the Lisp8266 Scheme runtime.
 *
 * The runtime is single-threaded: exactly one FreeRTOS task may touch the
 * Scheme heap. Values are machine words (`uintptr_t`): 4 bytes on the
 * ESP8266, 8 bytes when built for the host test environment.
 */
#ifndef LISP_H
#define LISP_H

#include <stdint.h>
#include <stddef.h>
#include <setjmp.h>

#include "lisp/config.h"

/* ------------------------------------------------------------------ */
/* Values                                                              */
/* ------------------------------------------------------------------ */

typedef uintptr_t value;

#define TAG_MASK 3u

#define IS_FIXNUM(v) (((v) & TAG_MASK) == 1u)
#define IS_CHAR(v)   (((v) & TAG_MASK) == 2u)
#define IS_SPECIAL(v)(((v) & TAG_MASK) == 3u)
#define IS_PTR(v)    (((v) & TAG_MASK) == 0u && (v) != 0u)

#define FIXNUM(n)     ((value)(((value)(intptr_t)(n) << 2) | 1u))
#define FIXNUM_VAL(v) ((intptr_t)(v) >> 2)
/* Exact integers use a 30-bit fixnum fast path on every platform so the
 * device and the host behave identically. Larger exact values become
 * INTEGER objects (int32), then flonums. */
#define FIXNUM_MAX    ((intptr_t)0x1FFFFFFF)
#define FIXNUM_MIN    ((intptr_t)(-0x20000000))

#define CHAR(c)     ((value)(((value)(uintptr_t)(c) << 2) | 2u))
#define CHAR_VAL(v) ((int)((value)(v) >> 2))

enum {
    SP_NIL = 0, SP_FALSE, SP_TRUE, SP_EOF, SP_VOID, SP_UNDEFINED, SP_UNBOUND,
    SP_INCOMPLETE
};
#define SPECIAL(id) ((value)(((value)(id) << 2) | 3u))
#define S_NIL       SPECIAL(SP_NIL)
#define S_FALSE     SPECIAL(SP_FALSE)
#define S_TRUE      SPECIAL(SP_TRUE)
#define S_EOF       SPECIAL(SP_EOF)
#define S_VOID      SPECIAL(SP_VOID)
#define S_UNDEF     SPECIAL(SP_UNDEFINED)
#define S_UNBOUND   SPECIAL(SP_UNBOUND)
#define S_INCOMPLETE SPECIAL(SP_INCOMPLETE)

#define TRUTHY(v) ((v) != S_FALSE)

/* Place large read-only tables in flash on the device. */
#if defined(__XTENSA__) || defined(__xtensa__)
#define LISP_FLASH __attribute__((section(".irom0.text")))
#else
#define LISP_FLASH
#endif

/* ------------------------------------------------------------------ */
/* Heap objects                                                        */
/* ------------------------------------------------------------------ */

enum {
    T_FREE = 0,
    T_PAIR,
    T_SYMBOL,
    T_STRING,
    T_VECTOR,
    T_BYTEVECTOR,
    T_CLOSURE,
    T_PRIMITIVE,
    T_ENV,
    T_PORT,
    T_FLONUM,
    T_INTEGER,
    T_ERROR,
    T_PROMISE,
    T_CONTINUATION,
    T_MACRO,
    T_VALUES,
    T_SYNTAX,
    T_ALIAS,
    T_LOC,
    T_FRAME,
    T_RESERVE,
    T_MAX
};

/* header word: bits 0-7 type, bit 8 mark, bits 9.. size in words (incl hdr) */
#define HDR_TYPE(h) ((uint32_t)((h) & 0xFFu))
#define HDR_MARK    0x100u
#define HDR_SIZE(h) ((uint32_t)((h) >> 9))
#define MK_HDR(t, n) ((uint32_t)(t) | ((uint32_t)(n) << 9))

#define VPAY(v) ((value *)(uintptr_t)(v))
#define VHDR(v) (VPAY(v)[-1])
#define VTYPE(v) (HDR_TYPE(VHDR(v)))
#define VSIZE(v) (HDR_SIZE(VHDR(v)))
#define VOFF(v) ((uint32_t)(((value *)(uintptr_t)(v)) - L.heap - 1))

#define CAR(v)      VPAY(v)[0]
#define CDR(v)      VPAY(v)[1]
#define SET_CAR(v, x) (VPAY(v)[0] = (value)(x))
#define SET_CDR(v, x) (VPAY(v)[1] = (value)(x))

#define SYM_GLOBAL(v)    VPAY(v)[0]
#define SYM_NEXT(v)      VPAY(v)[1]
#define SYM_NAME_LEN(v)  ((uint32_t)VPAY(v)[2])
#define SYM_NAME(v)      ((const char *)&VPAY(v)[3])

#define STR_LEN(v)   ((uint32_t)VPAY(v)[0])
#define STR_BYTES(v) ((char *)&VPAY(v)[1])

#define VEC_LEN(v)      ((uint32_t)VPAY(v)[0])
#define VEC_REF(v, i)   VPAY(v)[1 + (i)]
#define VEC_SET(v, i, x) (VPAY(v)[1 + (i)] = (value)(x))

#define BV_LEN(v)   ((uint32_t)VPAY(v)[0])
#define BV_BYTES(v) ((uint8_t *)&VPAY(v)[1])

#define CLO_PARAMS(v) VPAY(v)[0]
#define CLO_BODY(v)   VPAY(v)[1]
#define CLO_ENV(v)    VPAY(v)[2]
#define CLO_LOC(v)    VPAY(v)[3]
#define CLO_NAME(v)   VPAY(v)[4]

#define PRIM_DEF(v) ((const LispPrim *)(uintptr_t)VPAY(v)[0])

#define ENV_PARENT(v) VPAY(v)[0]
#define ENV_COUNT(v)  ((uint32_t)VPAY(v)[1])
#define ENV_SYM(v, i) VPAY(v)[2 + 2 * (i)]
#define ENV_VAL(v, i) VPAY(v)[3 + 2 * (i)]

#define PORT_KIND(v) VPAY(v)[0]
#define PORT_FD(v)   VPAY(v)[1]
#define PORT_BUF(v)  VPAY(v)[2]
#define PORT_LEN(v)  VPAY(v)[3]
#define PORT_POS(v)  VPAY(v)[4]
#define PORT_PEEK(v) VPAY(v)[5]
#define PORT_OPEN(v) VPAY(v)[6]
#define PORT_LINE(v) VPAY(v)[7]
#define PORT_COL(v)  VPAY(v)[8]

#define INT_VAL(v) ((int32_t)VPAY(v)[0])

#define ERR_MSG(v) VPAY(v)[0]
#define ERR_IRR(v) VPAY(v)[1]
#define ERR_KIND(v) VPAY(v)[2]
#define ERR_LOC(v) VPAY(v)[3]
#define ERR_BT(v)  VPAY(v)[4]

/* Source locations: (file line column), file #f when unknown. */
#define LOC_FILE(v) VPAY(v)[0]
#define LOC_LINE(v) ((int)VPAY(v)[1])
#define LOC_COL(v)  ((int)VPAY(v)[2])

#define PROM_EXPR(v) VPAY(v)[0]
#define PROM_ENV(v)  VPAY(v)[1]
#define PROM_DONE(v) VPAY(v)[2]
#define PROM_VAL(v)  VPAY(v)[3]

/* Continuations: captured machine chain, winders and owning run. */
#define CONT_CHAIN(v)   VPAY(v)[0]
#define CONT_WINDERS(v) VPAY(v)[1]
#define CONT_RUN(v)     ((int)VPAY(v)[2])

#define MACRO_CLOSURE(v) VPAY(v)[0]

/* Hygiene aliases: an identifier introduced by a syntax-rules template.  It is
 * a fresh symbol whose global cell holds an alias object pointing at the
 * original identifier and the macro definition environment. */
#define ALIAS_TARGET(v) VPAY(v)[0]
#define ALIAS_ENV(v)    VPAY(v)[1]

#define VALUES_COUNT(v) ((uint32_t)VPAY(v)[0])
#define VALUES_REF(v, i) VPAY(v)[1 + (i)]

static inline double flonum_get(value v)
{
    double d;
    __builtin_memcpy(&d, &VPAY(v)[0], sizeof(d));
    return d;
}

static inline void flonum_set(value v, double d)
{
    __builtin_memcpy(&VPAY(v)[0], &d, sizeof(d));
}

/* ------------------------------------------------------------------ */
/* Primitive definitions                                               */
/* ------------------------------------------------------------------ */

typedef struct LispPrim {
    const char *name;
    value (*fn)(value args);
    int16_t min_args;
    int16_t max_args; /* -1 = variadic */
} LispPrim;

/* ------------------------------------------------------------------ */
/* Runtime context                                                     */
/* ------------------------------------------------------------------ */

typedef struct LispRootRegion {
    void *start;
    size_t bytes;
} LispRootRegion;

typedef struct LispHandler {
    jmp_buf jb;
    struct LispHandler *prev;
    value winders;
    int depth;
} LispHandler;

/* Abstract machine state (see eval.c).  Kept in the runtime context so a
 * blocked FreeRTOS task can save and restore it. */
typedef struct Machine {
    value expr;
    value env;
    value val;
    value proc;
    value args;
    value kont;       /* continuation frame chain */
    int mode;
    int pending_reason;
    value pending_k;
    value pending_val;
} Machine;

typedef struct Lisp {
    value *heap;                 /* base of the Scheme heap */
    uint32_t heap_words;
    uint32_t free_words;
    uint32_t gc_count;
    value free_lists[LISP_FREE_CLASSES];
    value symbols[LISP_SYM_BUCKETS];
    value roots[LISP_ROOT_VALUES];
    int nroots;
    LispRootRegion root_regions[LISP_MAX_ROOT_REGIONS];
    int nroot_regions;
    void *stack_top;
    LispHandler *handlers;
    value raised;
    int eval_depth;
    int eval_max_depth;
    value winders;
    uint32_t gensym_counter;
    value cur_in;
    value cur_out;
    value cur_err;
    value current_loc;           /* location of the form being evaluated */
    Machine m;                   /* abstract machine registers */
    void *run;                   /* innermost machine run (C stack) */
    int run_counter;
    value reserve;               /* emergency block for error handling */
    int in_error;
    value *mark_stack;
    uint32_t mark_top;
    uint32_t mark_cap;
    uint8_t *mark_bits;
    uint32_t mark_bytes;
    int mark_overflow;
    int in_gc;
    int read_incomplete;
    value oom_error;
} Lisp;

extern Lisp L;

/* Well-known interned symbols. */
enum {
    K_QUOTE, K_IF, K_LAMBDA, K_DEFINE, K_SET, K_BEGIN,
    K_LET, K_LETSTAR, K_LETREC, K_COND, K_CASE, K_AND, K_OR,
    K_WHEN, K_UNLESS, K_DO, K_QUASIQUOTE, K_UNQUOTE, K_UNQUOTE_SPLICING,
    K_DEFINE_MACRO, K_GUARD, K_ELSE, K_ARROW, K_DELAY, K_FORCE,
    K_DEFINE_SYNTAX, K_LETRECSTAR,
    K_COUNT
};
extern value lisp_syms[K_COUNT];
#define S_QUOTE   lisp_syms[K_QUOTE]
#define S_IF      lisp_syms[K_IF]
#define S_LAMBDA  lisp_syms[K_LAMBDA]
#define S_DEFINE  lisp_syms[K_DEFINE]
#define S_SET     lisp_syms[K_SET]
#define S_BEGIN   lisp_syms[K_BEGIN]
#define S_LET     lisp_syms[K_LET]
#define S_LETSTAR lisp_syms[K_LETSTAR]
#define S_LETREC  lisp_syms[K_LETREC]
#define S_COND    lisp_syms[K_COND]
#define S_CASE    lisp_syms[K_CASE]
#define S_AND     lisp_syms[K_AND]
#define S_OR      lisp_syms[K_OR]
#define S_WHEN    lisp_syms[K_WHEN]
#define S_UNLESS  lisp_syms[K_UNLESS]
#define S_DO      lisp_syms[K_DO]
#define S_QQ      lisp_syms[K_QUASIQUOTE]
#define S_UNQUOTE lisp_syms[K_UNQUOTE]
#define S_UNQUOTE_SPLICING lisp_syms[K_UNQUOTE_SPLICING]
#define S_DEFINE_MACRO lisp_syms[K_DEFINE_MACRO]
#define S_GUARD   lisp_syms[K_GUARD]
#define S_ELSE    lisp_syms[K_ELSE]
#define S_ARROW   lisp_syms[K_ARROW]
#define S_DELAY   lisp_syms[K_DELAY]
#define S_FORCE   lisp_syms[K_FORCE]
#define S_DEFINE_SYNTAX lisp_syms[K_DEFINE_SYNTAX]
#define S_LETRECSTAR lisp_syms[K_LETRECSTAR]

/* Port kinds. */
enum {
    PORT_CONSOLE_IN = 0,
    PORT_CONSOLE_OUT,
    PORT_FILE_IN,
    PORT_FILE_OUT,
    PORT_STRING_IN,
    PORT_STRING_OUT,
    PORT_BV_IN,
    PORT_BV_OUT
};

/* ------------------------------------------------------------------ */
/* API                                                                 */
/* ------------------------------------------------------------------ */

void lisp_init(void *heap_mem, size_t heap_bytes);
void lisp_set_stack_top(void *p);
void lisp_gc(void);
void lisp_gc_add_root(void *start, size_t bytes);

value lisp_alloc(uint32_t type, uint32_t fields);
value cons(value a, value b);
value make_string(const char *s, size_t len);
value make_string_cstr(const char *s);
value make_symbol_n(const char *s, size_t len);
value lisp_intern(const char *s);
value lisp_intern_n(const char *s, size_t len);
int lisp_parse_number(const char *tok, size_t len, value *out);
value make_vector(uint32_t len);
value make_bytevector(uint32_t len);
value make_flonum(double d);
value make_integer(int64_t n);
value make_error(value msg, value irritants);
value make_error_kind(value msg, value irritants, value kind);
value make_port(int kind, int fd);
value make_string_input_port(const char *s, size_t len);
value make_string_output_port(void);
value make_location(value file, int line, int col);

int lisp_list_length(value list);
value lisp_arg(value args, int i);

void lisp_error(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void lisp_read_error(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void lisp_file_error(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void lisp_raise(value v) __attribute__((noreturn));

/* Pretty-print an error object (message, source location, backtrace). */
void lisp_print_error(value err, value port);

void lisp_define_prim(const LispPrim *def);
void lisp_define_prims(const LispPrim *defs, size_t n);
void lisp_define_const(const char *name, value v);

value lisp_read(value port);
value lisp_read_located(value port, int *line, int *col);
value lisp_read_string(const char *s);
void lisp_write(value v, value port, int display);

value lisp_eval(value expr, value env);
value lisp_eval_global(value expr);
int lisp_call_guarded(value proc, value *result);
value lisp_apply(value proc, value args);
value lisp_apply_argv(value proc, int argc, value *argv);
value lisp_load_string(const char *src);
value lisp_load_file(const char *path);

value lisp_env_new(value parent, int count);
value lisp_env_lookup(value sym, value env);
void lisp_env_define(value env, value sym, value val);
void lisp_env_set(value sym, value val, value env);

int port_read_char(value p);
int port_peek_char(value p);
void port_write_char(value p, int ch);
void port_write_bytes(value p, const void *bytes, size_t n);
void port_flush(value p);
int port_close(value p);

value lisp_make_syntax(value spec, value env);
value lisp_syntax_expand(value sx, value form);

/* Hygiene helpers: fresh interned identifier, alias object, and identifier
 * resolution (returns the original symbol for an alias). */
value lisp_gensym(const char *prefix);
value make_alias(value target, value env);
value lisp_resolve_id(value id);

/* Boot library (embedded Scheme source). */
extern const char lisp_boot_scm[];

/* Subsystem registration. */
void lisp_core_init(void);
void lisp_eval_init(void);
void lisp_port_init(void);

/* ------------------------------------------------------------------ */
/* Platform layer (implemented by src/esp or src/native)                */
/* ------------------------------------------------------------------ */

int lisp_plat_console_read(void *buf, int len);
int lisp_plat_console_write(const void *buf, int len);
int lisp_plat_console_pending(void);

int lisp_plat_open(const char *path, int for_write, int append);
int lisp_plat_read(int fd, void *buf, int len);
int lisp_plat_write(int fd, const void *buf, int len);
int lisp_plat_close(int fd);
int lisp_plat_unlink(const char *path);
int lisp_plat_rename(const char *from, const char *to);
long lisp_plat_size(int fd);
int lisp_plat_list(const char *dir,
                   void (*cb)(const char *name, uint32_t size, void *ud),
                   void *ud);

/* Called when an error escapes all handlers. Must not return. */
void lisp_plat_fatal(void) __attribute__((noreturn));

/* Terminate the runtime (native: process exit, device: reboot). */
void lisp_plat_exit(int code) __attribute__((noreturn));

/* Periodic safe point used by the evaluator: service platform events,
 * feed the watchdog, etc.  Must not allocate unboundedly. */
void lisp_plat_idle(void);

/* Non-zero (and cleared) when the user asked to interrupt evaluation. */
int lisp_plat_break_requested(void);

/* Scan an additional stack range conservatively (used by the collector for
 * blocked Scheme tasks). */
void lisp_gc_scan_stack_range(void *lo, void *hi);

/* Platform hook: scan stacks of other blocked Scheme tasks. */
void lisp_plat_gc_scan(void);

/* Called by lisp_init for platform-specific startup (may be empty). */
void lisp_plat_init(void);

#endif
