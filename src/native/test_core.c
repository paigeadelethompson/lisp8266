/*
 * test_core.c - data types, lists, strings, vectors, symbols, macros.
 */
#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

void test_core(void)
{
    test_begin("core");

    /* pairs and lists */
    test_check_expr("'(1 2 3)", "(1 2 3)");
    test_check_expr("(cons 1 2)", "(1 . 2)");
    test_check_expr("(car '(1 2))", "1");
    test_check_expr("(cdr '(1 2))", "(2)");
    test_check_expr("(let ((p (cons 1 2))) (set-car! p 3) p)", "(3 . 2)");
    test_check_expr("(let ((p (cons 1 2))) (set-cdr! p 3) p)", "(1 . 3)");
    test_check_expr("(length '(a b c))", "3");
    test_check_expr("(append '(1) '(2 3) '(4))", "(1 2 3 4)");
    test_check_expr("(append)", "()");
    test_check_expr("(append '(1) 2)", "(1 . 2)");
    test_check_expr("(reverse '(1 2))", "(2 1)");
    test_check_expr("(list-tail '(1 2 3) 1)", "(2 3)");
    test_check_expr("(list-ref '(1 2 3) 2)", "3");
    test_check_expr("(list-copy '(1 2))", "(1 2)");
    test_check_expr("(memq 'b '(a b c))", "(b c)");
    test_check_expr("(memv 2 '(1 2 3))", "(2 3)");
    test_check_expr("(member \"b\" '(\"a\" \"b\"))", "(\"b\")");
    test_check_expr("(assq 'b '((a . 1) (b . 2)))", "(b . 2)");
    test_check_expr("(assv 2 '((1 . a) (2 . b)))", "(2 . b)");
    test_check_expr("(assoc \"b\" '((\"a\" . 1) (\"b\" . 2)))", "(\"b\" . 2)");
    test_check_expr("(equal? '(1 (2 #(3))) '(1 (2 #(3))))", "#t");
    test_check_expr("(equal? '(1 (2 3)) '(1 (2 4)))", "#f");
    test_check_expr("(list? '(1 2))", "#t");
    test_check_expr("(list? '(1 . 2))", "#f");
    test_check_expr("(pair? '())", "#f");
    test_check_expr("(null? '())", "#t");

    /* symbols */
    test_check_expr("(eq? 'abc (string->symbol \"abc\"))", "#t");
    test_check_expr("(symbol->string 'abc)", "\"abc\"");
    test_check_expr("(symbol=? 'a 'a)", "#t");
    test_check_expr("(symbol? 'a)", "#t");
    test_check_expr("(symbol? \"a\")", "#f");

    /* strings */
    test_check_expr("(string-append \"ab\" \"cd\")", "\"abcd\"");
    test_check_expr("(substring \"hello\" 1 3)", "\"el\"");
    test_check_expr("(string-length \"hello\")", "5");
    test_check_expr("(string-ref \"abc\" 1)", "#\\b");
    test_check_expr("(let ((s (make-string 3 #\\x))) (string-set! s 1 #\\y) s)", "\"xyx\"");
    test_check_expr("(string->list \"ab\")", "(#\\a #\\b)");
    test_check_expr("(list->string '(#\\a #\\b))", "\"ab\"");
    test_check_expr("(string-copy \"hello\" 1 3)", "\"el\"");
    test_check_expr("(string-upcase \"aBc\")", "\"ABC\"");
    test_check_expr("(string=? \"a\" \"a\")", "#t");
    test_check_expr("(string<? \"a\" \"b\")", "#t");
    test_check_expr("(let ((s (make-string 4 #\\a))) (string-fill! s #\\z) s)", "\"zzzz\"");

    /* characters */
    test_check_expr("(char->integer #\\A)", "65");
    test_check_expr("(integer->char 66)", "#\\B");
    test_check_expr("(char<? #\\a #\\b)", "#t");
    test_check_expr("(char-upcase #\\a)", "#\\A");
    test_check_expr("(char-alphabetic? #\\a)", "#t");
    test_check_expr("(char-numeric? #\\a)", "#f");

    /* vectors */
    test_check_expr("(vector 1 2)", "#(1 2)");
    test_check_expr("(vector-ref #(a b) 1)", "b");
    test_check_expr("(let ((v (make-vector 2 0))) (vector-set! v 0 9) v)", "#(9 0)");
    test_check_expr("(vector->list #(1 2))", "(1 2)");
    test_check_expr("(list->vector '(1 2))", "#(1 2)");
    test_check_expr("(vector-append #(1) #(2 3))", "#(1 2 3)");
    test_check_expr("(vector-copy #(1 2 3) 1 3)", "#(2 3)");
    test_check_expr("(let ((v (make-vector 3 0))) (vector-fill! v 5) v)", "#(5 5 5)");

    /* bytevectors */
    test_check_expr("(bytevector 1 2 3)", "#u8(1 2 3)");
    test_check_expr("(bytevector-u8-ref #u8(1 2) 1)", "2");
    test_check_expr("(let ((b (make-bytevector 2 0))) (bytevector-u8-set! b 0 7) b)", "#u8(7 0)");
    test_check_expr("(utf8->string #u8(104 105))", "\"hi\"");
    test_check_expr("(string->utf8 \"hi\")", "#u8(104 105)");

    /* procedures and higher order */
    test_check_expr("(apply + 1 2 '(3 4))", "10");
    test_check_expr("(map (lambda (x) (* x x)) '(1 2 3))", "(1 4 9)");
    test_check_expr("(map + '(1 2) '(10 20))", "(11 22)");
    test_check_expr("(let ((acc '())) (for-each (lambda (x) (set! acc (cons x acc))) '(1 2 3)) acc)", "(3 2 1)");
    test_check_expr("(procedure? car)", "#t");
    test_check_expr("(procedure? 'car)", "#f");

    /* definitions */
    test_check_expr("(begin (define x 10) x)", "10");
    test_check_expr("(begin (define (f x) (+ x 1)) (f 4))", "5");
    test_check_expr("((lambda (a . rest) (cons a rest)) 1 2 3)", "(1 2 3)");
    test_check_expr("((lambda args args) 1 2)", "(1 2)");
    test_check_expr("(let ((x 1)) (define y 2) (+ x y))", "3");
    test_check_expr("(begin (define x 1) (set! x 2) x)", "2");

    /* macros and quasiquote */
    test_check_expr("`(1 ,(+ 1 1) ,@(list 3 4))", "(1 2 3 4)");
    test_check_expr("`(a `(b ,(c)))", "(a (quasiquote (b (unquote (c)))))");
    test_check_expr("(begin (define-macro (my-if c a b) `(cond (,c ,a) (else ,b))) (my-if #t 1 2))", "1");
    test_check_expr("(begin (define-macro (swap! a b) `(let ((tmp ,a)) (set! ,a ,b) (set! ,b tmp))) (define p 1) (define q 2) (swap! p q) (list p q))", "(2 1)");
    test_check_expr("(let ((x 2)) `(x ,x))", "(x 2)");
    test_check_expr("`#(1 ,(+ 1 1))", "#(1 2)");

    /* R7RS extras */
    test_check_expr("(make-list 3 'x)", "(x x x)");
    test_check_expr("(let ((l (list 1 2 3))) (list-set! l 1 9) l)", "(1 9 3)");
    test_check_expr("(let ((v (vector 1 2 3 4))) (vector-copy! v 1 v 0 2) v)", "#(1 1 2 4)");
    test_check_expr("(let ((s (make-string 4 #\\-))) (string-copy! s 1 \"ab\") s)", "\"-ab-\"");
    test_check_expr("(let ((b (make-bytevector 4 0))) (bytevector-copy! b 1 #u8(7 8)) b)", "#u8(0 7 8 0)");
    test_check_expr("(digit-value #\\7)", "7");
    test_check_expr("(digit-value #\\a)", "#f");
    test_check_expr("(char-foldcase #\\A)", "#\\a");
    test_check_expr("(string-foldcase \"AbC\")", "\"abc\"");
    test_check_expr("(square 5)", "25");
    test_check_expr("(square 1.5)", "2.25");
    test_check_expr("(and (memq 'lisp8266 (features)) (memq 'r7rs (features)) 'yes)", "yes");
    test_check_expr("(pair? (memq 'complex (features)))", "#t");
    test_check_expr("(cond-expand (wifi 'wifi) (else 'no-wifi))", "no-wifi");
    test_check_expr("(cond-expand (exact-division 'ed) (else 'no-ed))", "ed");
    test_check_expr("(interaction-environment)", "()");
    test_check_expr("(environment '(scheme base))", "()");
}
