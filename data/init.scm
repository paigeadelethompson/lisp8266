; Lisp8266 extended library - loaded from SPIFFS at boot when present.
; These definitions live in RAM, so trim this file if the Scheme heap is tight.

(define (filter pred lst)
  (let loop ((l lst) (acc '()))
    (cond ((null? l) (reverse acc))
          ((pred (car l)) (loop (cdr l) (cons (car l) acc)))
          (else (loop (cdr l) acc)))))

(define (fold-left f acc lst)
  (let loop ((acc acc) (l lst))
    (if (null? l) acc (loop (f acc (car l)) (cdr l)))))

(define (fold-right f acc lst)
  (if (null? lst) acc (f (car lst) (fold-right f acc (cdr lst)))))

(define (last-pair x)
  (if (pair? (cdr x)) (last-pair (cdr x)) x))

(define (with-exception-handler handler thunk)
  (guard (e (#t (handler e))) (thunk)))

(define (raise-continuable obj) (raise obj))

(define (vector-map f v) (list->vector (map f (vector->list v))))
(define (vector-for-each f v) (for-each f (vector->list v)))
(define (string-map f s) (list->string (map f (string->list s))))
(define (string-for-each f s) (for-each f (string->list s)))

(define (sort less? lst)
  (define (insert x l)
    (cond ((null? l) (list x))
          ((less? x (car l)) (cons x l))
          (else (cons (car l) (insert x (cdr l))))))
  (let loop ((l lst) (acc '()))
    (if (null? l) acc (loop (cdr l) (insert (car l) acc)))))

(define (make-parameter init . conv)
  (let ((convert (if (null? conv) (lambda (x) x) (car conv)))
        (value (if (null? conv) init ((car conv) init))))
    (lambda args
      (if (null? args)
          value
          (let ((old value))
            (set! value (convert (car args)))
            old)))))

(define-macro (parameterize bindings . body)
  `(let ((params (list ,@(map car bindings)))
         (vals (list ,@(map cadr bindings))))
     (let ((olds (map (lambda (p) (p)) params)))
       (dynamic-wind
        (lambda () (for-each (lambda (p v) (p v)) params vals))
        (lambda () (begin ,@body))
        (lambda () (for-each (lambda (p v) (p v)) params olds))))))

; Example: uncomment to run a script at boot
; (load "main.scm")
