/*
 * test_numbers.c - numeric tower edge cases (fixnum, integer, flonum).
 */
#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

void test_numbers(void)
{
    test_begin("numbers");

    test_check_expr("(+ 1 2 3)", "6");
    test_check_expr("(+)", "0");
    test_check_expr("(*)", "1");
    test_check_expr("(- 5)", "-5");
    test_check_expr("(* 2 3 4)", "24");
    test_check_expr("(- 10 3 2)", "5");
    test_check_expr("(/ 12 3)", "4");
    test_check_expr("(/ 1 2)", "0.5");
    test_check_expr("(/ 1)", "1");
    test_check_expr("(quotient -7 3)", "-2");
    test_check_expr("(remainder -7 3)", "-1");
    test_check_expr("(modulo -7 3)", "2");
    test_check_expr("(modulo 7 -3)", "-2");
    test_check_expr("(remainder 7 -3)", "1");

    /* fixnum overflow promotes to integer then flonum */
    test_check_expr("(+ 536870911 1)", "536870912");
    test_check_expr("(* 100000 100000)", "10000000000.0");

    test_check_expr("(= 1 1.0)", "#t");
    test_check_expr("(eqv? 1 1.0)", "#f");
    test_check_expr("(eqv? 2 2)", "#t");
    test_check_expr("(eqv? 1.5 1.5)", "#t");
    test_check_expr("(< 1 2 3)", "#t");
    test_check_expr("(< 1 3 2)", "#f");
    test_check_expr("(<= 1 1 2)", "#t");
    test_check_expr("(> 3 2)", "#t");
    test_check_expr("(max 1 2.0)", "2.0");
    test_check_expr("(min 1 2.0)", "1");
    test_check_expr("(max 1 5 3)", "5");

    test_check_expr("(abs -5)", "5");
    test_check_expr("(abs -5.5)", "5.5");
    test_check_expr("(expt 2 10)", "1024");
    test_check_expr("(expt 2 40)", "1099511627776.0");
    test_check_expr("(expt 2.0 3)", "8.0");
    test_check_expr("(sqrt 16)", "4");
    test_check_expr("(sqrt 9)", "3");
    test_check_expr("(< 1.414213  (sqrt 2) 1.414214)", "#t");

    test_check_expr("(floor -1.2)", "-2.0");
    test_check_expr("(ceiling -1.2)", "-1.0");
    test_check_expr("(truncate -1.7)", "-1.0");
    test_check_expr("(round 2.5)", "2.0");
    test_check_expr("(round 3.5)", "4.0");
    test_check_expr("(round -2.5)", "-2.0");

    test_check_expr("(exact->inexact 3)", "3.0");
    test_check_expr("(inexact->exact 3.0)", "3");
    test_check_expr("(exact? 3)", "#t");
    test_check_expr("(exact? 3.0)", "#f");
    test_check_expr("(inexact? 3.0)", "#t");
    test_check_expr("(integer? 3.0)", "#t");
    test_check_expr("(integer? 3.5)", "#f");

    test_check_expr("(number->string 255 16)", "\"ff\"");
    test_check_expr("(string->number \"ff\" 16)", "255");
    test_check_expr("(string->number \"1.5\")", "1.5");
    test_check_expr("(string->number \"nope\")", "#f");

    test_check_expr("(bitwise-and 12 10)", "8");
    test_check_expr("(bitwise-ior 8 4)", "12");
    test_check_expr("(bitwise-xor 12 10)", "6");
    test_check_expr("(bitwise-not 0)", "-1");
    test_check_expr("(arithmetic-shift 1 10)", "1024");
    test_check_expr("(arithmetic-shift 16 -2)", "4");

    test_check_expr("(odd? 3)", "#t");
    test_check_expr("(even? 4)", "#t");
    test_check_expr("(zero? 0)", "#t");
    test_check_expr("(positive? -1)", "#f");
    test_check_expr("(negative? -1)", "#t");

    /* errors */
    test_check_expr("(guard (e (#t 'err)) (/ 1 0))", "err");
    test_check_expr("(guard (e (#t 'err)) (quotient 1 0))", "err");
    test_check_expr("(guard (e (#t 'err)) (+ 1 \"x\"))", "err");
    test_check_expr("(guard (e (#t 'err)) (car 5))", "err");

    /* R7RS extras */
    test_check_expr("(call-with-values (lambda () (floor/ 7 2)) list)", "(3 1)");
    test_check_expr("(call-with-values (lambda () (floor/ -7 2)) list)", "(-4 1)");
    test_check_expr("(call-with-values (lambda () (truncate/ -7 2)) list)", "(-3 -1)");
    test_check_expr("(floor-quotient -7 2)", "-4");
    test_check_expr("(floor-remainder -7 2)", "1");
    test_check_expr("(truncate-quotient -7 2)", "-3");
    test_check_expr("(truncate-remainder -7 2)", "-1");
    test_check_expr("(call-with-values (lambda () (exact-integer-sqrt 17)) list)", "(4 1)");
    test_check_expr("(call-with-values (lambda () (exact-integer-sqrt 16)) list)", "(4 0)");
    test_check_expr("(exp 0)", "1.0");
    test_check_expr("(log 1)", "0.0");
    test_check_expr("(sin 0)", "0.0");
    test_check_expr("(< 0.785  (atan 1 1) 0.786)", "#t");
    test_check_expr("(nan? (/ 0.0 0.0))", "#t");
    test_check_expr("(finite? 1)", "#t");
    test_check_expr("(infinite? (/ 1.0 0.0))", "#t");
}
