# Scheme dialect

Lisp8266 implements an R7RS-small-style Scheme on top of a compact runtime
written for the ESP8266.  This page documents what is supported and where the
implementation deviates from the standard.

## Supported

- Proper tail calls.
- `lambda` with fixed, rest (`(lambda args ...)`) and dotted parameters.
- Internal definitions at the start of a body (letrec* semantics).
- Core forms: `quote`, `if`, `define`, `set!`, `begin`, `lambda`,
  `define-macro`, `guard`, `delay`.
- Derived forms: `let` (including named `let`), `let*`, `letrec`, `cond`
  (including `=>`), `case`, `and`, `or`, `when`, `unless`, `do`, `quasiquote`.
- Procedures: `apply`, `map`, `for-each`, `call/cc`, `dynamic-wind`, `values`,
  `call-with-values`, `eval`, `load`, `force`, `make-promise`.
- Errors: `error`, `raise`, `guard`, `error-object?`,
  `error-object-message`, `error-object-irritants`.
- Data types: pairs and lists, symbols, booleans, characters, strings,
  vectors, bytevectors, ports (console, file, string), exact integers
  (fixnum + 32-bit integer objects), inexact flonums, procedures,
  continuations, promises, error objects.
- Macros via `define-macro` (non-hygienic, evaluated at expansion time).

## Deviations and limits

- **No bignums or rationals.**  Exact integers are 30-bit fixnums or 32-bit
  integer objects; results beyond that become flonums.  `(/ 1 2)` is `0.5`,
  not `1/2`.
- **`call/cc` is an escape continuation.**  It works for early exit and
  `dynamic-wind`, but invoking a continuation after its dynamic extent has
  ended is an error (full re-entrant continuations are on the roadmap).
- **Strings are byte strings.**  `string-length`, `string-ref` and
  `string-set!` work on bytes, not Unicode code points.  UTF-8 text passes
  through unchanged.
- **No `syntax-rules`** yet; use `define-macro`.
- No complex numbers, no `case-lambda`, no `define-record-type`, no
  `let-values`/`define-values` (use `call-with-values`).
- `eqv?` on procedures is identity; exactness is tracked but not preserved by
  all operations (overflowing exact arithmetic becomes inexact).
- The reader does not support datum labels (`#1=`) or directive comments
  beyond `#!` line comments.

## Memory model

The runtime owns a fixed heap (default 24 KB, smaller on constrained boots)
and uses a mark-sweep collector with conservative stack scanning.  Allocation
failure raises a recoverable `out of memory` error when a handler is active.
`(gc)` forces a collection and `(heap-stats)` reports usage.

## Macros

```scheme
(define-macro (unless c . body)
  `(if ,c #f (begin ,@body)))

(define-macro (swap! a b)
  `(let ((tmp ,a)) (set! ,a ,b) (set! ,b tmp)))
```

Macros receive their arguments unevaluated and return the form to expand.
Expansion is repeated until the form stops changing (with a limit of 1000
expansions).
