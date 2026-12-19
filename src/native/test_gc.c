/*
 * test_gc.c - collector stress: churn, retention, port buffers, OOM recovery.
 */
#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

void test_gc(void)
{
    test_begin("gc");

    test_check_expr("(begin (gc) (gc) 42)", "42");
    test_check_expr("(begin (gc) (+ 1 2))", "3");

    /* retained data must survive collections */
    test_check_expr("(let ((l (map identity (vector->list (make-vector 100 7)))))"
                    " (gc) (fold-left + 0 l))", "700");
    test_check_expr("(let ((v (make-vector 50 'keep))) (gc) (vector-ref v 49))", "keep");
    test_check_expr("(let ((s (make-string 100 #\\x))) (string-set! s 0 #\\y) (gc)"
                    " (string-ref s 0))", "#\\y");

    /* string port buffer growth across collections */
    test_check_expr("(let ((p (open-output-string)))"
                    " (do ((i 0 (+ i 1))) ((= i 100)) (write-string \"0123456789\" p))"
                    " (string-length (get-output-string p)))", "1000");

    /* allocation churn */
    test_check_expr("(begin"
                    "  (define (churn n acc)"
                    "    (if (= n 0) acc"
                    "        (let ((tmp (map (lambda (x) (cons x x)) '(1 2 3 4 5))))"
                    "          (churn (- n 1) (if (= (modulo n 100) 0)"
                    "                            (cons (length tmp) acc) acc)))))"
                    "  (length (churn 2000 '())))", "20");
    test_check_expr("(let ((keep (list 1 2 3 4 5)))"
                    " (do ((i 0 (+ i 1))) ((= i 2000) keep)"
                    "   (map (lambda (x) (make-string 20 x)) '(1 2 3)))"
                    " (gc) (length keep))", "5");

    /* heap exhaustion is a recoverable error, and the runtime keeps going */
    test_check_expr("(begin"
                    " (guard (e (#t 'oom))"
                    "   (let loop ((i 0) (keep '()))"
                    "     (loop (+ i 1) (cons (make-string 20 #\\x) keep))))"
                    " (length (list 1 2 3)))", "3");
}
