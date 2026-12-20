/*
 * test_ports.c - string, console and file ports.
 */
#include "lisp/lisp.h"
#include "tests.h"
#include "test_util.h"

void test_ports(void)
{
    test_begin("ports");

    test_check_expr("(read (open-input-string \"(1 2)\"))", "(1 2)");
    test_check_expr("(let ((p (open-input-string \"ab\"))) (list (read-char p) (read-char p) (read-char p)))", "(#\\a #\\b #<eof>)");
    test_check_expr("(let ((p (open-input-string \"ab\"))) (peek-char p) (read-char p))", "#\\a");
    test_check_expr("(read-line (open-input-string \"hi\\nthere\"))", "\"hi\"");
    test_check_expr("(read-line (open-input-string \"\"))", "#<eof>");
    test_check_expr("(call-with-output-string (lambda (p) (display 42 p)))", "\"42\"");
    test_check_expr("(call-with-output-string (lambda (p) (write \"x\" p)))", "\"\\\"x\\\"\"");
    test_check_expr("(let ((p (open-output-string))) (write '(1 \"a\") p) (get-output-string p))", "\"(1 \\\"a\\\")\"");
    test_check_expr("(input-port? (open-input-string \"\"))", "#t");
    test_check_expr("(output-port? (open-output-string))", "#t");
    test_check_expr("(port? 42)", "#f");
    test_check_expr("(eof-object? (eof-object))", "#t");

    test_check_expr("(begin (define p (open-output-file \"/tmp/lisp8266-test.txt\"))"
                    " (display \"hello\" p) (close-port p)"
                    " (define q (open-input-file \"/tmp/lisp8266-test.txt\"))"
                    " (define s (read-line q)) (close-port q) s)", "\"hello\"");
    test_check_expr("(file-exists? \"/tmp/lisp8266-test.txt\")", "#t");
    test_check_expr("(file-size \"/tmp/lisp8266-test.txt\")", "5");
    test_check_expr("(begin (rename-file \"/tmp/lisp8266-test.txt\" \"/tmp/lisp8266-test2.txt\")"
                    " (file-exists? \"/tmp/lisp8266-test2.txt\"))", "#t");
    test_check_expr("(begin (delete-file \"/tmp/lisp8266-test2.txt\")"
                    " (file-exists? \"/tmp/lisp8266-test2.txt\"))", "#f");

    /* byte I/O and bytevector ports */
    test_check_expr("(read-string 3 (open-input-string \"hello\"))", "\"hel\"");
    test_check_expr("(read-string 3 (open-input-string \"\"))", "#<eof>");
    test_check_expr("(read-u8 (open-input-string \"A\"))", "65");
    test_check_expr("(peek-u8 (open-input-string \"A\"))", "65");
    test_check_expr("(let ((p (open-output-string))) (write-u8 65 p) (get-output-string p))", "\"A\"");
    test_check_expr("(read-bytevector 2 (open-input-string \"AB\"))", "#u8(65 66)");
    test_check_expr("(let ((p (open-output-bytevector))) (write-bytevector #u8(1 2) p) (get-output-bytevector p))", "#u8(1 2)");
    test_check_expr("(let ((p (open-input-bytevector #u8(65 66)))) (list (read-u8 p) (read-u8 p) (read-u8 p)))", "(65 66 #<eof>)");
    test_check_expr("(binary-port? (open-input-bytevector #u8()))", "#t");
    test_check_expr("(textual-port? (open-input-string \"\"))", "#t");
    test_check_expr("(begin (define p (open-output-string)) (close-port p) (port-open? p))", "#f");
    test_check_expr("(begin (define p (open-input-string \"x\")) (port-open? p))", "#t");

    /* error kinds */
    test_check_expr("(guard (e ((read-error? e) 'read-error)) (read (open-input-string \"(1 . 2 3)\")))", "read-error");
    test_check_expr("(guard (e ((file-error? e) 'file-error)) (open-input-file \"/no/such/file\"))", "file-error");

    /* file helpers and include */
    test_check_expr("(begin (call-with-output-file \"/tmp/lisp8266-in.txt\""
                    " (lambda (p) (display \"42\" p)))"
                    " (with-input-from-file \"/tmp/lisp8266-in.txt\" (lambda () (read))))", "42");
    test_check_expr("(begin (call-with-output-file \"/tmp/lisp8266-inc.scm\""
                    " (lambda (p) (display \"(define included-value 42)\" p)))"
                    " (include \"/tmp/lisp8266-inc.scm\") included-value)", "42");
}
