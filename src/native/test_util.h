/*
 * test_util.h - tiny assertion helpers for the native test suites.
 */
#ifndef TEST_UTIL_H
#define TEST_UTIL_H

void test_begin(const char *name);
void test_check(const char *what, int condition);
void test_check_expr(const char *expr, const char *expected);

int test_checks(void);
int test_failures(void);

#endif
