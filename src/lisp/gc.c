/*
 * gc.c - mark-sweep garbage collector with conservative stack scanning.
 *
 * Mark bits live in a side bitmap, never in object data: with conservative
 * root scanning a bogus interior pointer may be treated as an object, and
 * writing a mark into its "header" could corrupt live data.  A side bitmap
 * makes such false marks harmless (they can only retain memory).
 *
 * Only the task that owns the Scheme heap may call into the collector.  C
 * locals are found by conservatively scanning the task stack; static data is
 * covered by root regions registered with lisp_gc_add_root().
 */
#include <string.h>

#include "lisp/lisp.h"

static int gc_progress;

static void gc_trace(value v);

static int bit_test(uint32_t off)
{
    return (L.mark_bits[off >> 3] >> (off & 7)) & 1;
}

static void bit_set(uint32_t off)
{
    L.mark_bits[off >> 3] |= (uint8_t)(1u << (off & 7));
}

static void gc_mark(value v)
{
    if (!IS_PTR(v))
        return;

    value *p = VPAY(v);
    if (p <= L.heap || p >= L.heap + L.heap_words)
        return;

    uint32_t off = (uint32_t)(p - L.heap) - 1;
    value hdr = L.heap[off];
    uint32_t type = HDR_TYPE(hdr);
    uint32_t size = HDR_SIZE(hdr);

    if (type == T_FREE || type >= T_MAX || size < 2)
        return;
    if (off + size > L.heap_words)
        return;
    if (bit_test(off))
        return;

    bit_set(off);
    gc_progress = 1;

    if (L.mark_top < L.mark_cap) {
        L.mark_stack[L.mark_top++] = v;
    } else {
        L.mark_overflow = 1;
    }
}

static void gc_trace(value v)
{
    switch (VTYPE(v)) {
    case T_PAIR:
        gc_mark(CAR(v));
        gc_mark(CDR(v));
        break;
    case T_SYMBOL:
        gc_mark(SYM_GLOBAL(v));
        gc_mark(SYM_NEXT(v));
        break;
    case T_VECTOR: {
        uint32_t n = VEC_LEN(v);
        for (uint32_t i = 0; i < n; i++)
            gc_mark(VEC_REF(v, i));
        break;
    }
    case T_CLOSURE:
        gc_mark(CLO_PARAMS(v));
        gc_mark(CLO_BODY(v));
        gc_mark(CLO_ENV(v));
        break;
    case T_ENV: {
        gc_mark(ENV_PARENT(v));
        uint32_t n = ENV_COUNT(v) * 2;
        for (uint32_t i = 0; i < n; i++)
            gc_mark(VPAY(v)[2 + i]);
        break;
    }
    case T_PORT:
        gc_mark(PORT_BUF(v));
        break;
    case T_ERROR:
        gc_mark(ERR_MSG(v));
        gc_mark(ERR_IRR(v));
        break;
    case T_PROMISE:
        gc_mark(PROM_EXPR(v));
        gc_mark(PROM_ENV(v));
        gc_mark(PROM_DONE(v));
        gc_mark(PROM_VAL(v));
        break;
    case T_CONTINUATION:
        gc_mark(CONT_WINDERS(v));
        break;
    case T_MACRO:
        gc_mark(MACRO_CLOSURE(v));
        break;
    case T_VALUES: {
        uint32_t n = VALUES_COUNT(v);
        for (uint32_t i = 0; i < n; i++)
            gc_mark(VALUES_REF(v, i));
        break;
    }
    default:
        break;
    }
}

static void gc_drain(void)
{
    while (L.mark_top) {
        value v = L.mark_stack[--L.mark_top];
        gc_trace(v);
    }
}

static void scan_region(void *start, size_t bytes)
{
    value *p = (value *)start;
    size_t n = bytes / sizeof(value);
    for (size_t i = 0; i < n; i++)
        gc_mark(p[i]);
}

static uintptr_t current_sp(void)
{
#if defined(__x86_64__)
    uintptr_t sp;
    __asm__ volatile ("mov %%rsp, %0" : "=r"(sp));
    return sp;
#elif defined(__i386__)
    uintptr_t sp;
    __asm__ volatile ("mov %%esp, %0" : "=r"(sp));
    return sp;
#elif defined(__XTENSA__) || defined(__xtensa__)
    uintptr_t sp;
    __asm__ volatile ("mov %0, a1" : "=r"(sp));
    return sp;
#else
    volatile char c;
    return (uintptr_t)&c;
#endif
}

static void gc_scan_stack(void)
{
    jmp_buf regs;
    setjmp(regs);

    uintptr_t sp = current_sp();
    uintptr_t top = (uintptr_t)L.stack_top;
    if (sp > top) {
        uintptr_t t = sp;
        sp = top;
        top = t;
    }

#if defined(__SANITIZE_ADDRESS__)
    /* The sanitizer poisons stack redzones; conservative scanning reads them. */
    extern void __asan_unpoison_memory_region(void const volatile *addr,
                                              size_t size);
    __asan_unpoison_memory_region((void const volatile *)sp, top - sp);
#endif

    scan_region((void *)sp, (size_t)(top - sp));
}

static void gc_sweep(void)
{
    for (uint32_t i = 0; i < LISP_FREE_CLASSES; i++)
        L.free_lists[i] = (value)0xFFFFFFFFu;

    uint32_t off = 0;
    uint32_t run_off = 0;
    uint32_t run_words = 0;
    L.free_words = 0;

    while (off < L.heap_words) {
        value hdr = L.heap[off];
        uint32_t type = HDR_TYPE(hdr);
        uint32_t size = HDR_SIZE(hdr);

        if (size < 2 || off + size > L.heap_words) {
            /* corrupted heap: stop collecting rather than looping forever */
            L.heap[off] = (value)MK_HDR(T_FREE, L.heap_words - off);
            size = L.heap_words - off;
            type = T_FREE;
        }

        if (type == T_FREE) {
            if (run_words == 0)
                run_off = off;
            run_words += size;
        } else if (bit_test(off)) {
            if (run_words) {
                if (run_words >= 2) {
                    uint32_t cls = run_words <= LISP_SMALL_MAX
                        ? run_words - 2 : LISP_FREE_CLASSES - 1;
                    L.heap[run_off] = (value)MK_HDR(T_FREE, run_words);
                    L.heap[run_off + 1] = L.free_lists[cls];
                    L.free_lists[cls] = (value)run_off;
                    L.free_words += run_words;
                }
                run_words = 0;
            }
        } else {
            if (type == T_PORT) {
                int fd = (int)PORT_FD((value)(uintptr_t)(L.heap + off + 1));
                if (fd >= 0)
                    lisp_plat_close(fd);
            }
            if (run_words == 0)
                run_off = off;
            run_words += size;
        }
        off += size;
    }

    if (run_words >= 2) {
        uint32_t cls = run_words <= LISP_SMALL_MAX
            ? run_words - 2 : LISP_FREE_CLASSES - 1;
        L.heap[run_off] = (value)MK_HDR(T_FREE, run_words);
        L.heap[run_off + 1] = L.free_lists[cls];
        L.free_lists[cls] = (value)run_off;
        L.free_words += run_words;
    }
}

void lisp_gc(void)
{
    if (L.in_gc)
        return;
    L.in_gc = 1;
    L.mark_top = 0;
    L.mark_overflow = 0;
    gc_progress = 0;
    memset(L.mark_bits, 0, L.mark_bytes);

    scan_region(&L, sizeof(L));
    for (int i = 0; i < L.nroot_regions; i++)
        scan_region(L.root_regions[i].start, L.root_regions[i].bytes);
    gc_scan_stack();
    gc_drain();

    /*
     * If the explicit mark stack overflowed, rescan every marked object
     * until a full pass adds no new marks.
     */
    while (L.mark_overflow) {
        L.mark_overflow = 0;
        gc_progress = 0;
        uint32_t off = 0;
        while (off < L.heap_words) {
            value hdr = L.heap[off];
            uint32_t size = HDR_SIZE(hdr);
            if (HDR_TYPE(hdr) != T_FREE && bit_test(off))
                gc_trace((value)(uintptr_t)(L.heap + off + 1));
            off += size;
        }
        gc_drain();
        if (!gc_progress)
            break;
    }

    gc_sweep();
    L.gc_count++;
    L.in_gc = 0;
}
