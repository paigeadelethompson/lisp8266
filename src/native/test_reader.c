/*
 * test_reader.c - reader/printer edge cases and incomplete-input handling.
 */
#include <string.h>

#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

static void check_incomplete(const char *src, int expect_incomplete)
{
    value port = make_string_input_port(src, strlen(src));
    value v = lisp_read(port);
    test_check(src, (L.read_incomplete != 0) == expect_incomplete);
    if (expect_incomplete)
        test_check(src, v == S_INCOMPLETE);
}

void test_reader(void)
{
    test_begin("reader");

    /* literals and round-trips */
    test_check_expr("'()", "()");
    test_check_expr("'#(1 2 3)", "#(1 2 3)");
    test_check_expr("'#u8(1 2 255)", "#u8(1 2 255)");
    test_check_expr("(read (open-input-string \"(a . b)\"))", "(a . b)");
    test_check_expr("(read (open-input-string \"(1 .5)\"))", "(1 0.5)");
    test_check_expr("(read (open-input-string \"(1 ... )\"))", "(1 ...)");
    test_check_expr("(read (open-input-string \"#\\\\x41\"))", "#\\A");
    test_check_expr("(read (open-input-string \"#\\\\space\"))", "#\\space");
    test_check_expr("(read (open-input-string \"#| c |# 42\"))", "42");
    test_check_expr("(read (open-input-string \"#| a #| b |# c |# 7\"))", "7");
    test_check_expr("(read (open-input-string \"#; (x) 7\"))", "7");
    test_check_expr("(read (open-input-string \"'a\"))", "(quote a)");
    test_check_expr("(read (open-input-string \"`(a ,b ,@c)\"))",
                    "(quasiquote (a (unquote b) (unquote-splicing c)))");
    test_check_expr("(read (open-input-string \"#t\"))", "#t");
    test_check_expr("(read (open-input-string \"#false\"))", "#f");
    test_check_expr("(read (open-input-string \"#x1f\"))", "31");
    test_check_expr("(read (open-input-string \"1e3\"))", "1000.0");
    test_check_expr("(read (open-input-string \"-7\"))", "-7");
    test_check_expr("(read (open-input-string \"1/2\"))", "1/2");
    test_check_expr("(read (open-input-string \"\\\"a\\\\nb\\\"\"))", "\"a\\nb\"");
    test_check_expr("(read (open-input-string \"\"))", "#<eof>");

    /* malformed input is a catchable error */
    test_check_expr("(guard (e (#t 'err)) (read (open-input-string \"(1 . 2 3)\")))", "err");
    test_check_expr("(guard (e (#t 'err)) (read (open-input-string \")\")))", "err");
    test_check_expr("(guard (e (#t 'err)) (read (open-input-string \"#u8(1 300)\")))", "err");
    test_check_expr("(guard (e (#t 'err)) (read (open-input-string \"#\\\\nosuchname\")))", "err");

    /* incomplete input */
    check_incomplete("(1 2", 1);
    check_incomplete("\"abc", 1);
    check_incomplete("#(1 2", 1);
    check_incomplete("'", 1);
    check_incomplete("#| comment", 1);
    check_incomplete("(#; 1", 1);
    check_incomplete("(1 2)", 0);
    check_incomplete("", 0);
    check_incomplete("42", 0);
    check_incomplete("; only a comment", 0);
}
