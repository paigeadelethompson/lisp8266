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
- **Continuations are fully re-entrant and multi-shot** within the Scheme
  evaluator: `call/cc` captures the whole continuation, which can be entered
  again any number of times, and `dynamic-wind` before/after thunks run
  correctly when leaving and re-entering dynamic extents.  The one limit is
  C-level boundaries: a continuation captured inside a hardware event
  callback, a `define-macro` transformer, or a task/REPL entry point can only
  be entered while that callback is still active (entering it later raises a
  clean error).
- **`syntax-rules` is hygienic for introduced identifiers.**  Template
  identifiers are renamed per expansion and resolve to their definition-site
  meaning, so they neither capture nor are captured by use-site bindings.
  Quoted data is not renamed.  `define-macro` remains non-hygienic.
- **Strings are byte strings.**  `string-length`, `string-ref` and
  `string-set!` work on bytes, not Unicode code points.  UTF-8 text passes
  through unchanged.
- `let-values` has `let*-values` scoping (each binding sees the previous
  ones); `define-values` does not support a rest formal.
- Records are tagged vectors: `record?`-style predicates work through the
  generated predicate, but records are not a disjoint type.
- No complex numbers, `case-lambda` supports fixed and rest formals only.
  Errors carry the source location of the top-level form being evaluated and
  a backtrace of pending procedure calls (`error-object-location` and
  `error-object-backtrace`, extensions); tail calls are collapsed in the
  backtrace, as usual.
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

;; R7RS syntax-rules (pattern matching with ellipsis, hygienic)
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
