/*
 * test_control.c - special forms, tail calls, continuations, errors, values.
 */
#include <string.h>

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

    /* continuations: full re-entry, multi-shot */
    test_check_expr("(+ 1 (call/cc (lambda (k) (k 10) 20)))", "11");
    test_check_expr("(call/cc (lambda (k) 42))", "42");
    test_check_expr("(call-with-current-continuation (lambda (k) (+ 1 (k 5))))", "5");
    test_check_expr("(begin (define k #f) (define n 0)"
                    " (+ 1 (call/cc (lambda (c) (set! k c) 1)))"
                    " (set! n (+ n 1))"
                    " (if (< n 3) (k 10) n))", "3");
    test_check_expr("(begin (define k #f) (define r '())"
                    " (define x (call/cc (lambda (c) (set! k c) 0)))"
                    " (set! r (cons x r))"
                    " (if (< x 2) (k (+ x 1)) (reverse r)))", "(0 1 2)");
    /* a continuation whose owning run has ended is a clean error */
    test_check_expr("(begin (define km #f)"
                    " (define-macro (m) (call/cc (lambda (c) (set! km c) 1)))"
                    " (m)"
                    " (guard (e (#t 'dead)) (km 2)))", "dead");
    /* a continuation captured in the outer run can be re-entered from a
     * nested run (here: a macro transformer) */
    test_check_expr("(begin (define kk #f) (define n 0)"
                    " (+ 1 (call/cc (lambda (c) (set! kk c) 1)))"
                    " (set! n (+ n 1))"
                    " (define-macro (jump) (if (< n 2) (kk 10) 0))"
                    " (jump)"
                    " n)", "2");

    /* dynamic-wind */
    test_check_expr("(begin (define log '()) (define (add x) (set! log (cons x log))) (dynamic-wind (lambda () (add 'in)) (lambda () (add 'body)) (lambda () (add 'out))) (reverse log))", "(in body out)");
    test_check_expr("(begin (define log '()) (define (add x) (set! log (cons x log))) (call/cc (lambda (k) (dynamic-wind (lambda () (add 'in)) (lambda () (k 'gone)) (lambda () (add 'out))))) (reverse log))", "(in out)");
    test_check_expr("(begin (define log '()) (define (add x) (set! log (cons x log)))"
                    " (guard (e (#t 'caught))"
                    "   (dynamic-wind (lambda () (add 'in))"
                    "                 (lambda () (error \"boom\"))"
                    "                 (lambda () (add 'out))))"
                    " (reverse log))", "(in out)");
    test_check_expr("(begin (define k #f) (define log '()) (define (add x) (set! log (cons x log))) (define n 0)"
                    " (dynamic-wind (lambda () (add 'in))"
                    "               (lambda () (call/cc (lambda (c) (set! k c))) (set! n (+ n 1)))"
                    "               (lambda () (add 'out)))"
                    " (if (< n 2) (k #f) (reverse log)))", "(in out in out)");

    /* errors */
    test_check_expr("(guard (e (#t 'caught)) (error \"boom\"))", "caught");
    test_check_expr("(guard (e ((error-object? e) (error-object-message e))) (error \"msg\" 1 2))", "\"msg\"");
    test_check_expr("(guard (e ((error-object? e) (error-object-irritants e))) (error \"msg\" 1 2))", "(1 2)");
    test_check_expr("(guard (e ((string? e) e)) (raise \"oops\"))", "\"oops\"");
    test_check_expr("(guard (e (else 'caught)) (raise 42))", "caught");
    test_check_expr("(guard (e ((error-object? e) 'caught)) (car 5))", "caught");
    test_check_expr("(with-exception-handler (lambda (e) 'handled) (lambda () (raise 'x)))", "handled");

    /* deep recursion is heap-based now; exhaustion is recoverable */
    test_check_expr("(guard (e (#t 'deep)) (let loop ((n 0)) (if (< n 300) (+ 1 (loop (+ n 1))) 0)))", "300");
    test_check_expr("(guard (e (#t 'oom)) (let loop ((n 0)) (+ 1 (loop (+ n 1)))))", "oom");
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

    /* R7RS binding forms and records */
    test_check_expr("(let-values (((a b) (values 1 2))) (+ a b))", "3");
    test_check_expr("(let-values (((a) 1) ((b) 2)) (list a b))", "(1 2)");
    test_check_expr("(letrec* ((x 1) (y (+ x 1))) y)", "2");
    test_check_expr("(guard (e (#t 'err)) (let ((x 1)) x (define y 2)))", "err");
    test_check_expr("(begin (define-values (x y) (values 10 20)) (+ x y))", "30");
    test_check_expr("((case-lambda (() 'zero) ((x) x) ((x y) (+ x y))) 1 2)", "3");
    test_check_expr("((case-lambda (() 'zero) ((x) x)) 5)", "5");
    test_check_expr("((case-lambda (() 'zero) ((x) x)))", "zero");
    test_check_expr("(begin (define-record-type point (make-point x y) point?"
                    " (x point-x set-point-x!) (y point-y))"
                    " (define p (make-point 1 2))"
                    " (list (point? p) (point-x p) (point-y p)"
                    "       (begin (set-point-x! p 9) (point-x p))))",
                    "(#t 1 2 9)");
    test_check_expr("(cond-expand (lisp8266 'yes) (else 'no))", "yes");
    test_check_expr("(cond-expand ((and r7rs (not no-such-feature)) 'yes) (else 'no))", "yes");
    test_check_expr("(cond-expand (no-such-feature 'yes) (else 'no))", "no");
    test_check_expr("(begin (define p (open-output-string))"
                    " (parameterize ((current-output-port p)) (display \"x\"))"
                    " (get-output-string p))", "\"x\"");

    /* syntax-rules */
    test_check_expr("(begin (define-syntax my-if"
                    "  (syntax-rules () ((_ c a b) (cond (c a) (else b)))))"
                    " (my-if #t 1 2))", "1");
    test_check_expr("(begin (define-syntax my-or"
                    "  (syntax-rules () ((_) #f) ((_ x) x)"
                    "    ((_ x rest ...) (let ((t x)) (if t t (my-or rest ...))))))"
                    " (my-or #f #f 7))", "7");
    test_check_expr("(begin (define-syntax my-cond"
                    "  (syntax-rules (else)"
                    "    ((_ (else e)) e)"
                    "    ((_ (c e) rest ...) (if c e (my-cond rest ...)))))"
                    " (my-cond (#f 1) (else 2)))", "2");
    test_check_expr("(begin (define-syntax build-list"
                    "  (syntax-rules () ((_ x ...) (list x ...))))"
                    " (build-list 1 2 3))", "(1 2 3)");
    test_check_expr("(begin (define-syntax swap!"
                    "  (syntax-rules () ((_ a b) (let ((tmp a)) (set! a b) (set! b tmp)))))"
                    " (define p 1) (define q 2) (swap! p q) (list p q))", "(2 1)");
    test_check_expr("(begin (define-syntax nested"
                    "  (syntax-rules () ((_ (a b) ...) (list (cons a b) ...))))"
                    " (nested (1 2) (3 4)))", "((1 . 2) (3 . 4))");

    /* hygiene: introduced bindings do not capture use-site identifiers */
    test_check_expr("(begin (define-syntax hy-or"
                    "  (syntax-rules () ((_) #f) ((_ x) x)"
                    "    ((_ x r ...) (let ((t x)) (if t t (hy-or r ...))))))"
                    " (let ((t 5)) (hy-or #f t)))", "5");
    test_check_expr("(begin (define-syntax hy-swap"
                    "  (syntax-rules () ((_ a b) (let ((tmp a)) (set! a b) (set! b tmp)))))"
                    " (let ((tmp 1) (b 2)) (hy-swap tmp b) (list tmp b)))", "(2 1)");
    /* free identifiers keep their definition-site meaning */
    test_check_expr("(begin (define-syntax hy-free"
                    "  (syntax-rules () ((_) (list 1 2))))"
                    " (let ((list vector)) (hy-free)))", "(1 2)");
    /* a macro introduced by a template still resolves to its macro binding */
    test_check_expr("(begin (define-syntax hy-m2 (syntax-rules () ((_) 42)))"
                    " (define-syntax hy-m1 (syntax-rules () ((_) (hy-m2))))"
                    " (hy-m1))", "42");
    /* keywords introduced by a template stay keywords */
    test_check_expr("(begin (define-syntax hy-cond"
                    "  (syntax-rules () ((_ x) (cond (x 1) (else 2)))))"
                    " (hy-cond #f))", "2");
    /* quoted data is not renamed */
    test_check_expr("(begin (define-syntax hy-quote"
                    "  (syntax-rules () ((_) 'foo)))"
                    " (eq? (hy-quote) 'foo))", "#t");
    test_check_expr("(begin (define-syntax hy-qq"
                    "  (syntax-rules () ((_ x) `(a ,x))))"
                    " (equal? (hy-qq 1) '(a 1)))", "#t");
    /* macro-introduced top-level definitions stay hidden */
    test_check_expr("(begin (define x 1)"
                    " (define-syntax hy-def (syntax-rules () ((_ v) (define x v))))"
                    " (hy-def 2) x)", "1");
    /* ... but are visible to the rest of the same expansion */
    test_check_expr("(begin (define-syntax hy-helper"
                    "  (syntax-rules () ((_ v) (begin (define h v) h))))"
                    " (hy-helper 7))", "7");

    /* source locations are attached to error objects */
    test_check_expr("(guard (e (#t (error-object-location e))) (error \"boom\"))",
                    "(#f 1 1)");
    test_check_expr("(guard (e (#t (car (cdr (error-object-location e)))))"
                    " (car '()))", "1");
    test_check_expr("(guard (e (#t (error-object-location e))) (error \"boom\"))",
                    "(#f 1 1)");
    {
        value r = lisp_load_string(
            "(define loc1 #f)\n"
            "(guard (e (#t (set! loc1 (error-object-location e))))\n"
            "  (error \"boom\"))\n"
            "loc1");
        value port = make_string_output_port();
        lisp_write(r, port, 0);
        char actual[64];
        uint32_t n = PORT_BUF(port) == S_NIL ? 0 : (uint32_t)PORT_LEN(port);
        if (n > sizeof(actual) - 1)
            n = sizeof(actual) - 1;
        if (n)
            memcpy(actual, BV_BYTES(PORT_BUF(port)), n);
        actual[n] = '\0';
        test_check("multi-line error location", strcmp(actual, "(#f 2 1)") == 0);
    }

    /* backtraces: pending procedure calls, innermost first, tail calls collapsed */
    test_check_expr("(begin (define (bt-inner x) (car x))"
                    " (define (bt-outer x) (list (bt-inner x)))"
                    " (guard (e (#t (length (error-object-backtrace e)))) (bt-outer '())))", "2");
    test_check_expr("(begin (define (bt-inner2 x) (car x))"
                    " (define (bt-outer2 x) (bt-inner2 x))"
                    " (guard (e (#t (length (error-object-backtrace e)))) (bt-outer2 '())))", "1");
    test_check_expr("(guard (e (#t (error-object-backtrace e))) (car '()))", "()");
    test_check_expr("(guard (e (#t (error-object-backtrace e))) (error \"x\"))", "()");
}
