/*
 * test_util.c - tiny assertion helpers for the native test suites.
 */
#include <stdio.h>
#include <string.h>

#include "lisp/lisp.h"
#include "test_util.h"

static int checks;
static int failures;
static const char *current = "?";

void test_begin(const char *name)
{
    current = name;
}

void test_check(const char *what, int condition)
{
    checks++;
    if (!condition) {
        failures++;
        printf("FAIL [%s] %s\n", current, what);
    }
}

void test_check_expr(const char *expr, const char *expected)
{
    checks++;
    char guarded[1024];
    snprintf(guarded, sizeof(guarded), "(guard (e (#t 'ERROR)) %s)", expr);
    value r = lisp_load_string(guarded);

    value port = make_string_output_port();
    lisp_write(r, port, 0);

    char actual[256];
    uint32_t n = PORT_BUF(port) == S_NIL ? 0 : (uint32_t)PORT_LEN(port);
    if (n > sizeof(actual) - 1)
        n = sizeof(actual) - 1;
    if (n)
        memcpy(actual, BV_BYTES(PORT_BUF(port)), n);
    actual[n] = '\0';

    if (strcmp(actual, expected) != 0) {
        failures++;
        printf("FAIL [%s] %s\n  expected: %s\n  actual:   %s\n",
               current, expr, expected, actual);
    }
}

int test_checks(void)
{
    return checks;
}

int test_failures(void)
{
    return failures;
}
