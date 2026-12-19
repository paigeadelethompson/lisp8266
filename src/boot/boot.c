/*
 * boot.c - the embedded boot library.
 *
 * Deliberately tiny: every definition costs Scheme heap at runtime.  The
 * richer standard library lives in data/init.scm and is loaded from SPIFFS
 * when present.
 */
#include "lisp/lisp.h"

const char lisp_boot_scm[] LISP_FLASH =
    "; Lisp8266 embedded boot library\n"
    "(define (caar x) (car (car x)))\n"
    "(define (cadr x) (car (cdr x)))\n"
    "(define (cdar x) (cdr (car x)))\n"
    "(define (cddr x) (cdr (cdr x)))\n"
    "(define (caddr x) (car (cdr (cdr x))))\n"
    "(define (identity x) x)\n"
    "(define (assert x) (if x #t (error \"assertion failed\")))\n"
    "(define (call-with-output-string proc)\n"
    "  (let ((port (open-output-string)))\n"
    "    (proc port)\n"
    "    (get-output-string port)))\n"
    "(define (call-with-input-string str proc)\n"
    "  (proc (open-input-string str)))\n";
