/*
 * test_control.c - special forms, tail calls, continuations, errors, values.
 */
#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

void test_control(void)
{
    test_begin("control");

    test_check_expr("(if #t 1 2)", "1");
    test_check_expr("(if #f 1 2)", "2");
    test_check_expr("(if #f 1)", "#<void>");
    test_check_expr("(begin 1 2 3)", "3");
    test_check_expr("(begin)", "#<void>");

    test_check_expr("(let ((x 2) (y 3)) (* x y))", "6");
    test_check_expr("(let* ((x 2) (y (+ x 3))) y)", "5");
    test_check_expr("(letrec ((even? (lambda (n) (if (= n 0) #t (odd? (- n 1))))) (odd? (lambda (n) (if (= n 0) #f (even? (- n 1)))))) (even? 10))", "#t");
    test_check_expr("(let loop ((i 0) (acc 0)) (if (< i 10) (loop (+ i 1) (+ acc i)) acc))", "45");
    test_check_expr("(cond ((= 1 2) 'no) ((= 1 1) 'yes) (else 'no))", "yes");
    test_check_expr("(cond ((assv 2 '((1 . a) (2 . b))) => cdr) (else 'no))", "b");
    test_check_expr("(cond)", "#<void>");
    test_check_expr("(case 2 ((1) 'one) ((2 3) 'two) (else 'other))", "two");
    test_check_expr("(case 9 ((1) 'one) (else 'other))", "other");
    test_check_expr("(and 1 2 3)", "3");
    test_check_expr("(and)", "#t");
    test_check_expr("(and 1 #f 3)", "#f");
    test_check_expr("(or #f #f 5)", "5");
    test_check_expr("(or)", "#f");
    test_check_expr("(when #t 1 2)", "2");
    test_check_expr("(unless #f 1 2)", "2");
    test_check_expr("(do ((i 0 (+ i 1)) (acc '() (cons i acc))) ((= i 3) acc))", "(2 1 0)");
    test_check_expr("(do ((i 0 (+ i 1))) ((= i 3) i))", "3");

    /* proper tail calls */
    test_check_expr("(let loop ((i 0)) (if (< i 200000) (loop (+ i 1)) i))", "200000");
    test_check_expr("(begin (define (count n) (if (= n 0) 'done (count (- n 1)))) (count 100000))", "done");
    test_check_expr("(begin (define (fact n) (if (= n 0) 1 (* n (fact (- n 1))))) (fact 10))", "3628800");

    /* continuations */
    test_check_expr("(+ 1 (call/cc (lambda (k) (k 10) 20)))", "11");
    test_check_expr("(call/cc (lambda (k) 42))", "42");
    test_check_expr("(call-with-current-continuation (lambda (k) (+ 1 (k 5))))", "5");
    test_check_expr("(begin (define k #f) (+ 1 (call/cc (lambda (c) (set! k c) 1))) (guard (e (#t 'invalid)) (k 10)))", "invalid");

    /* dynamic-wind */
    test_check_expr("(begin (define log '()) (define (add x) (set! log (cons x log))) (dynamic-wind (lambda () (add 'in)) (lambda () (add 'body)) (lambda () (add 'out))) (reverse log))", "(in body out)");
    test_check_expr("(begin (define log '()) (define (add x) (set! log (cons x log))) (call/cc (lambda (k) (dynamic-wind (lambda () (add 'in)) (lambda () (k 'gone)) (lambda () (add 'out))))) (reverse log))", "(in out)");

    /* errors */
    test_check_expr("(guard (e (#t 'caught)) (error \"boom\"))", "caught");
    test_check_expr("(guard (e ((error-object? e) (error-object-message e))) (error \"msg\" 1 2))", "\"msg\"");
    test_check_expr("(guard (e ((error-object? e) (error-object-irritants e))) (error \"msg\" 1 2))", "(1 2)");
    test_check_expr("(guard (e ((string? e) e)) (raise \"oops\"))", "\"oops\"");
    test_check_expr("(guard (e (else 'caught)) (raise 42))", "caught");
    test_check_expr("(guard (e ((error-object? e) 'caught)) (car 5))", "caught");
    test_check_expr("(with-exception-handler (lambda (e) 'handled) (lambda () (raise 'x)))", "handled");

    /* recursion limit is recoverable */
    test_check_expr("(guard (e (#t 'deep)) (let loop ((n 0)) (if (< n 1000) (+ 1 (loop (+ n 1))) 0)))", "deep");
    test_check_expr("(begin (guard (e (#t 'deep)) (let loop ((n 0)) (if (< n 1000) (+ 1 (loop (+ n 1))) 0))) (+ 1 2))", "3");

    /* multiple values */
    test_check_expr("(call-with-values (lambda () (values 1 2)) +)", "3");
    test_check_expr("(call-with-values (lambda () (values 1 2)) list)", "(1 2)");
    test_check_expr("(call-with-values (lambda () (values)) list)", "()");
    test_check_expr("(call-with-values (lambda () 7) list)", "(7)");
    test_check_expr("(values 1)", "1");

    /* promises */
    test_check_expr("(force (delay (+ 1 2)))", "3");
    test_check_expr("(force (make-promise 7))", "7");
    test_check_expr("(promise? (delay 1))", "#t");

    /* eval */
    test_check_expr("(eval '(let ((x 2)) (* x 3)))", "6");

    /* extended library from data/init.scm */
    test_check_expr("(filter odd? '(1 2 3 4 5))", "(1 3 5)");
    test_check_expr("(fold-left + 0 '(1 2 3))", "6");
    test_check_expr("(fold-right cons '() '(1 2 3))", "(1 2 3)");
    test_check_expr("(sort < '(3 1 2))", "(1 2 3)");
    test_check_expr("(let ((p (make-parameter 1))) (list (p) (parameterize ((p 2)) (p)) (p)))", "(1 2 1)");
}
