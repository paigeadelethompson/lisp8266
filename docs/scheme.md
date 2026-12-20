# Scheme dialect

Lisp8266 implements an R7RS-small-style Scheme on top of a compact runtime
written for the ESP8266.  This page documents what is supported and where the
implementation deviates from the standard.

## Supported

- Proper tail calls.
- `lambda` with fixed, rest (`(lambda args ...)`) and dotted parameters.
- Internal definitions at the start of a body (letrec* semantics); a
  definition in expression context is an error.
- Core forms: `quote`, `if`, `define`, `set!`, `begin`, `lambda`,
  `define-macro`, `define-syntax` + `syntax-rules`, `guard`, `delay`.
- Derived forms: `let` (including named `let`), `let*`, `letrec`, `letrec*`,
  `cond` (including `=>`), `case`, `and`, `or`, `when`, `unless`, `do`,
  `quasiquote`, `cond-expand`, `include`, `let-values`, `let*-values`,
  `define-values`, `case-lambda`, `define-record-type`, `parameterize`.
- Procedures: `apply`, `map` (multi-list), `for-each`, `call/cc`,
  `dynamic-wind`, `values`, `call-with-values`, `eval`, `load`, `force`,
  `make-promise`, `make-parameter`.
- Errors: `error`, `raise`, `guard`, `with-exception-handler`,
  `error-object?`, `error-object-message`, `error-object-irritants`,
  `read-error?`, `file-error?`.
- Ports: textual and binary string/bytevector/file/console ports,
  `read-string`, `read-u8`, `peek-u8`, `write-u8`, `read-bytevector`,
  `write-bytevector`, `call-with-input-file`, `call-with-output-file`,
  `with-input-from-file`, `with-output-to-file`, `port-open?`.
- Data types: pairs and lists, symbols, booleans, characters, strings,
  vectors, bytevectors, ports, exact integers (fixnum + 32-bit integer
  objects), inexact flonums, procedures, continuations, promises, error
  objects, records (vector-backed).
- Full procedure set of R7RS-small for these types, including the `floor/`
  and `truncate/` families, `exact-integer-sqrt`, `exp`/`log`/trigonometry,
  `nan?`/`finite?`/`infinite?`, `features`, `environment`,
  `interaction-environment`, `exit`/`emergency-exit`.

## Deviations and limits

- **No bignums or rationals.**  Exact integers are 30-bit fixnums or 32-bit
  integer objects; results beyond that become flonums.  `(/ 1 2)` is `0.5`,
  not `1/2`.
- **`call/cc` is an escape continuation.**  It works for early exit and
  `dynamic-wind` unwinding, but invoking a continuation after its dynamic
  extent has ended raises an error.  Full re-entrant continuations require
  replacing the recursive evaluator with an explicit-stack machine.
- **`syntax-rules` is not hygienic.**  Pattern variables are substituted
  correctly, but identifiers introduced by a template keep their meaning at
  the use site (same limitation as `define-macro`).
- **Strings are byte strings.**  `string-length`, `string-ref` and
  `string-set!` work on bytes, not Unicode code points.  UTF-8 text passes
  through unchanged.
- `let-values` has `let*-values` scoping (each binding sees the previous
  ones); `define-values` does not support a rest formal.
- Records are tagged vectors: `record?`-style predicates work through the
  generated predicate, but records are not a disjoint type.
- No complex numbers, `case-lambda` supports fixed and rest formals only,
  and there is no source-location/backtrace information on errors yet.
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

Two macro systems are available:

```scheme
;; non-hygienic, evaluated at expansion time
(define-macro (unless c . body)
  `(if ,c #f (begin ,@body)))

;; R7RS syntax-rules (pattern matching with ellipsis, not hygienic)
(define-syntax my-or
  (syntax-rules ()
    ((_) #f)
    ((_ x) x)
    ((_ x rest ...) (let ((t x)) (if t t (my-or rest ...))))))
```

Macros receive their arguments unevaluated.  Expansion repeats until the
form stops changing (limit: 1000 expansions).

## Concurrency

`spawn`, `task-yield`, `task-sleep`, `task-id` and `task-count` run Scheme
code in additional FreeRTOS tasks serialized by a global interpreter lock
(see `docs/hardware.md`).  This is preemptive-ish concurrency with a shared
heap, not isolated threads: all tasks see the same global environment.
