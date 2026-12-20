/*
 * main.c - host-side test runner and script interpreter for the native env.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

static void run_all(size_t heap_bytes)
{
    void *heap = malloc(heap_bytes);
    if (!heap) {
        printf("FAIL: cannot allocate %zu byte heap\n", heap_bytes);
        return;
    }
    char anchor;
    lisp_set_stack_top(&anchor);
    lisp_init(heap, heap_bytes);
    lisp_core_init();
    lisp_eval_init();
    lisp_port_init();
    lisp_load_string(lisp_boot_scm);
    lisp_load_file("data/init.scm");

    printf("heap %zu bytes: %u/%u words free after boot, %u GCs\n",
           heap_bytes, (unsigned)L.free_words, (unsigned)L.heap_words,
           (unsigned)L.gc_count);

    test_reader();
    test_core();
    test_numbers();
    test_control();
    test_ports();
    test_gc();

    printf("heap %zu bytes: done, %u GCs\n", heap_bytes,
           (unsigned)L.gc_count);
    free(heap);
}

static void run_files(int argc, char **argv)
{
    char anchor;
    lisp_set_stack_top(&anchor);
    size_t heap_bytes = 512 * 1024;
    /* Test hooks: LISP_HEAP overrides the heap size (to mimic the device),
     * LISP_NO_INIT skips data/init.scm (the device REPL boots without it). */
    const char *henv = getenv("LISP_HEAP");
    if (henv) heap_bytes = (size_t)strtoul(henv, NULL, 0);
    void *heap = malloc(heap_bytes);
    lisp_init(heap, heap_bytes);
    lisp_core_init();
    lisp_eval_init();
    lisp_port_init();
    lisp_load_string(lisp_boot_scm);
    if (!getenv("LISP_NO_INIT"))
        lisp_load_file("data/init.scm");

    for (int i = 1; i < argc; i++) {
        value r = lisp_load_file(argv[i]);
        lisp_write(r, L.cur_out, 0);
        port_write_char(L.cur_out, '\n');
    }
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) {
        run_files(argc, argv);
        return 0;
    }

    run_all(128 * 1024);
    run_all(256 * 1024);

    printf("TOTAL: %d checks, %d failures\n",
           test_checks(), test_failures());
    return test_failures() ? 1 : 0;
}
