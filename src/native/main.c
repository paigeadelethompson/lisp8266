/*
 * main.c - host-side test runner and script interpreter for the native env.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lisp/lisp.h"

static int failures;
static int checks;

static void check(const char *expr, const char *expected)
{
    checks++;
    char guarded[1024];
    snprintf(guarded, sizeof(guarded), "(guard (e (#t 'ERROR)) %s)", expr);
    value r = lisp_load_string(guarded);

    value port = make_string_output_port();
    lisp_write(r, port, 0);

    char actual[256];
    size_t n = (size_t)PORT_LEN(port);
    if (PORT_BUF(port) != S_NIL)
        memcpy(actual, BV_BYTES(PORT_BUF(port)), n > 255 ? 255 : n);
    else
        n = 0;
    actual[n > 255 ? 255 : n] = '\0';

    if (strcmp(actual, expected) != 0) {
        printf("FAIL: %s\n  expected: %s\n  actual:   %s\n",
               expr, expected, actual);
        failures++;
    }
}

static void run_suite(void)
{
    /* numbers */
    check("(+ 1 2 3)", "6");
    check("(* 2 3 4)", "24");
    check("(- 10 3 2)", "5");
    check("(- 5)", "-5");
    check("(/ 12 3)", "4");
    check("(/ 1 2)", "0.5");
    check("(/ 1)", "1");
    check("(quotient 7 2)", "3");
    check("(remainder -7 3)", "-1");
    check("(modulo -7 3)", "2");
    check("(= 1 1.0)", "#t");
    check("(eqv? 1 1.0)", "#f");
    check("(eqv? 1.5 1.5)", "#t");
    check("(< 1 2 3)", "#t");
    check("(<= 1 1 2)", "#t");
    check("(> 3 2)", "#t");
    check("(abs -5)", "5");
    check("(sqrt 16)", "4");
    check("(sqrt 2)", "1.4142135623731");
    check("(expt 2 10)", "1024");
    check("(expt 2.0 3)", "8.0");
    check("(number->string 255 16)", "\"ff\"");
    check("(string->number \"ff\" 16)", "255");
    check("(string->number \"1.5\")", "1.5");
    check("(string->number \"nope\")", "#f");
    check("(round 2.5)", "2.0");
    check("(round 3.5)", "4.0");
    check("(floor -1.2)", "-2.0");
    check("(exact->inexact 3)", "3.0");
    check("(inexact->exact 3.0)", "3");
    check("(bitwise-and 12 10)", "8");
    check("(arithmetic-shift 1 10)", "1024");
    check("(max 1 5 3)", "5");
    check("(min 1 5 3)", "1");

    /* pairs and lists */
    check("'(1 2 3)", "(1 2 3)");
    check("(car '(1 2))", "1");
    check("(cdr '(1 2))", "(2)");
    check("(cons 1 2)", "(1 . 2)");
    check("(append '(1 2) '(3) '(4 5))", "(1 2 3 4 5)");
    check("(reverse '(1 2 3))", "(3 2 1)");
    check("(length '(a b c))", "3");
    check("(list-ref '(a b c) 1)", "b");
    check("(list-tail '(a b c) 2)", "(c)");
    check("(memv 2 '(1 2 3))", "(2 3)");
    check("(member \"b\" '(\"a\" \"b\"))", "(\"b\")");
    check("(assoc \"b\" '((\"a\" . 1) (\"b\" . 2)))", "(\"b\" . 2)");
    check("(assq 'b '((a . 1) (b . 2)))", "(b . 2)");
    check("(equal? '(1 (2 3)) '(1 (2 3)))", "#t");
    check("(equal? '(1 (2 3)) '(1 (2 4)))", "#f");
    check("(list? '(1 2))", "#t");
    check("(list? '(1 . 2))", "#f");

    /* special forms */
    check("(let ((x 2) (y 3)) (* x y))", "6");
    check("(let* ((x 2) (y (+ x 3))) y)", "5");
    check("(letrec ((even? (lambda (n) (if (= n 0) #t (odd? (- n 1)))))"
          "         (odd? (lambda (n) (if (= n 0) #f (even? (- n 1))))))"
          "  (even? 10))", "#t");
    check("(cond ((= 1 2) 'no) ((= 1 1) 'yes) (else 'no))", "yes");
    check("(cond ((assv 2 '((1 . a) (2 . b))) => cdr) (else 'no))", "b");
    check("(case 2 ((1) 'one) ((2 3) 'two) (else 'other))", "two");
    check("(and 1 2 3)", "3");
    check("(and 1 #f 3)", "#f");
    check("(or #f #f 5)", "5");
    check("(when #t 1 2)", "2");
    check("(unless #f 1 2)", "2");
    check("(do ((i 0 (+ i 1)) (acc '() (cons i acc))) ((= i 3) acc))", "(2 1 0)");
    check("(do ((i 0 (+ i 1))) ((= i 3) i))", "3");
    check("(let loop ((i 0)) (if (< i 5) (loop (+ i 1)) i))", "5");
    check("(begin (define (fact n) (if (= n 0) 1 (* n (fact (- n 1))))) (fact 10))",
          "3628800");
    check("(let ((x 1)) (define y 2) (+ x y))", "3");
    check("((lambda (a . rest) (cons a rest)) 1 2 3)", "(1 2 3)");
    check("((lambda args args) 1 2)", "(1 2)");
    check("(begin (define x 10) (set! x 20) x)", "20");

    /* proper tail calls */
    check("(let loop ((i 0)) (if (< i 200000) (loop (+ i 1)) i))", "200000");
    check("(begin (define (count n) (if (= n 0) 'done (count (- n 1)))) (count 100000))",
          "done");

    /* macros and quasiquote */
    check("`(1 ,(+ 1 1) ,@(list 3 4))", "(1 2 3 4)");
    check("`(a `(b ,(c)))", "(a (quasiquote (b (unquote (c)))))");
    check("(begin (define-macro (my-if c a b) `(cond (,c ,a) (else ,b)))"
          " (my-if #t 1 2))", "1");
    check("(begin (define-macro (swap! a b) `(let ((tmp ,a)) (set! ,a ,b) (set! ,b tmp)))"
          " (define p 1) (define q 2) (swap! p q) (list p q))", "(2 1)");

    /* strings, chars, vectors, bytevectors */
    check("(string-append \"ab\" \"cd\")", "\"abcd\"");
    check("(substring \"hello\" 1 3)", "\"el\"");
    check("(string-length \"hello\")", "5");
    check("(string-ref \"abc\" 1)", "#\\b");
    check("(eq? (string->symbol \"foo\") 'foo)", "#t");
    check("(symbol->string 'foo)", "\"foo\"");
    check("(string->list \"ab\")", "(#\\a #\\b)");
    check("(list->string (list #\\a #\\b))", "\"ab\"");
    check("(string=? \"abc\" \"abc\" \"abc\")", "#t");
    check("(char->integer #\\A)", "65");
    check("(integer->char 66)", "#\\B");
    check("(char-upcase #\\a)", "#\\A");
    check("(vector->list #(1 2 3))", "(1 2 3)");
    check("(list->vector '(1 2))", "#(1 2)");
    check("(vector-ref #(a b) 1)", "b");
    check("(make-vector 3 7)", "#(7 7 7)");
    check("(bytevector-u8-ref #u8(1 2 3) 1)", "2");
    check("(bytevector-length #u8(1 2 3))", "3");
    check("(utf8->string #u8(104 105))", "\"hi\"");

    /* ports */
    check("(read (open-input-string \"(1 2)\"))", "(1 2)");
    check("(let ((p (open-input-string \"ab\"))) (list (read-char p) (read-char p) (read-char p)))",
          "(#\\a #\\b #<eof>)");
    check("(let ((p (open-input-string \"ab\"))) (peek-char p) (read-char p))", "#\\a");
    check("(call-with-output-string (lambda (p) (display 42 p)))", "\"42\"");
    check("(call-with-output-string (lambda (p) (write \"x\" p)))", "\"\\\"x\\\"\"");
    check("(read-line (open-input-string \"hi\\nthere\"))", "\"hi\"");
    check("(begin (define p (open-output-file \"/tmp/lisp8266-test.txt\"))"
          " (display \"hello\" p) (close-port p)"
          " (define q (open-input-file \"/tmp/lisp8266-test.txt\"))"
          " (define s (read-line q)) (close-port q) s)", "\"hello\"");
    check("(file-exists? \"/tmp/lisp8266-test.txt\")", "#t");

    /* errors and control */
    check("(guard (e (#t 'caught)) (error \"boom\"))", "caught");
    check("(guard (e ((error-object? e) (error-object-message e))) (error \"msg\" 1 2))",
          "\"msg\"");
    check("(guard (e ((string? e) e)) (raise \"oops\"))", "\"oops\"");
    check("(guard (e ((error-object? e) 'caught)) (car 5))", "caught");
    check("(+ 1 (call/cc (lambda (k) (k 10) 20)))", "11");
    check("(call/cc (lambda (k) 42))", "42");
    check("(begin (define log '()) (define (add x) (set! log (cons x log)))"
          " (dynamic-wind (lambda () (add 'in)) (lambda () (add 'body))"
          "               (lambda () (add 'out)))"
          " (reverse log))", "(in body out)");
    check("(begin (define log '()) (define (add x) (set! log (cons x log)))"
          " (call/cc (lambda (k) (dynamic-wind (lambda () (add 'in))"
          "   (lambda () (k 'gone)) (lambda () (add 'out)))))"
          " (reverse log))", "(in out)");
    check("(call-with-values (lambda () (values 1 2)) +)", "3");
    check("(call-with-values (lambda () (values 1 2)) list)", "(1 2)");
    check("(call-with-values (lambda () 7) list)", "(7)");
    check("(force (delay (+ 1 2)))", "3");
    check("(eval '(+ 1 2))", "3");
    check("(guard (e (#t 'deep))"
          " (let loop ((n 0)) (if (< n 1000) (+ 1 (loop (+ n 1))) 0)))", "deep");

    /* higher order */
    check("(map (lambda (x) (* x x)) '(1 2 3))", "(1 4 9)");
    check("(map + '(1 2) '(10 20))", "(11 22)");
    check("(apply + 1 2 '(3 4))", "10");
    check("(filter odd? '(1 2 3 4 5))", "(1 3 5)");
    check("(fold-left + 0 '(1 2 3))", "6");
    check("(sort < '(3 1 2))", "(1 2 3)");

    /* GC stress */
    check("(begin (gc) (gc) 42)", "42");
    check("(let ((l (map identity (vector->list (make-vector 100 7)))))"
          " (gc) (fold-left + 0 l))", "700");
    check("(let ((s (make-string 100 #\\x))) (string-set! s 0 #\\y) (gc)"
          " (string-ref s 0))", "#\\y");
    check("(begin"
          "  (define (churn n acc)"
          "    (if (= n 0) acc"
          "        (let ((tmp (map (lambda (x) (cons x x)) '(1 2 3 4 5))))"
          "          (churn (- n 1) (if (= (modulo n 100) 0)"
          "                            (cons (length tmp) acc) acc)))))"
          "  (length (churn 2000 '())))", "20");
    check("(let ((keep (list 1 2 3 4 5)))"
          " (do ((i 0 (+ i 1))) ((= i 2000) keep)"
          "   (map (lambda (x) (make-string 20 x)) '(1 2 3)))"
          " (gc) (length keep))", "5");
}

static void run_all(size_t heap_bytes)
{
    void *heap = malloc(heap_bytes);
    if (!heap) {
        printf("FAIL: cannot allocate %zu byte heap\n", heap_bytes);
        failures++;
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
    run_suite();
    printf("heap %zu bytes: %u GCs total\n", heap_bytes, (unsigned)L.gc_count);
    free(heap);
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        char anchor;
        lisp_set_stack_top(&anchor);
        size_t heap_bytes = 512 * 1024;
        void *heap = malloc(heap_bytes);
        lisp_init(heap, heap_bytes);
        lisp_core_init();
        lisp_eval_init();
        lisp_port_init();
        lisp_load_string(lisp_boot_scm);
        for (int i = 1; i < argc; i++) {
            value r = lisp_load_file(argv[i]);
            value p = make_string_output_port();
            lisp_write(r, p, 0);
            port_write_char(p, '\n');
            lisp_write(r, L.cur_out, 1);
            port_write_char(L.cur_out, '\n');
        }
        return 0;
    }

    run_all(48 * 1024);
    run_all(256 * 1024);

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
