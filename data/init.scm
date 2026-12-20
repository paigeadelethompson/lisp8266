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

; --- ports -----------------------------------------------------------

(define (call-with-port port proc)
  (dynamic-wind (lambda () #t)
                (lambda () (proc port))
                (lambda () (close-port port))))

(define (call-with-input-file path proc)
  (call-with-port (open-input-file path) proc))

(define (call-with-output-file path proc)
  (call-with-port (open-output-file path) proc))

(define (with-input-from-file path thunk)
  (let ((p (open-input-file path))
        (old (current-input-port)))
    (dynamic-wind
      (lambda () (set-current-input-port! p))
      thunk
      (lambda () (set-current-input-port! old) (close-port p)))))

(define (with-output-to-file path thunk)
  (let ((p (open-output-file path))
        (old (current-output-port)))
    (dynamic-wind
      (lambda () (set-current-output-port! p))
      thunk
      (lambda () (set-current-output-port! old) (close-port p)))))

; current ports as R7RS parameter objects (the converter keeps the C
; runtime's notion of the current port in sync)
(define current-input-port
  (make-parameter (current-input-port)
                  (lambda (p) (set-current-input-port! p) p)))
(define current-output-port
  (make-parameter (current-output-port)
                  (lambda (p) (set-current-output-port! p) p)))
(define current-error-port
  (make-parameter (current-error-port)
                  (lambda (p) (set-current-error-port! p) p)))

; --- binding forms ---------------------------------------------------

(define-macro (let-values bindings . body)
  (if (null? bindings)
      `(begin ,@body)
      `(call-with-values
         (lambda () ,(cadr (car bindings)))
         (lambda ,(car (car bindings))
           (let-values ,(cdr bindings) ,@body)))))

(define-macro (let*-values bindings . body)
  `(let-values ,bindings ,@body))

(define-macro (define-values formals expr)
  (let ((tmp (gensym)))
    `(begin
       (define ,tmp (call-with-values (lambda () ,expr) list))
       ,@(let loop ((f formals) (i 0))
           (cond ((null? f) '())
                 ((pair? f)
                  (cons `(define ,(car f) (list-ref ,tmp ,i))
                        (loop (cdr f) (+ i 1))))
                 (else (list `(define ,f (list-tail ,tmp ,i)))))))))

(define (required-count formals)
  (let loop ((f formals) (n 0))
    (if (pair? f) (loop (cdr f) (+ n 1)) n)))

(define-macro (case-lambda . clauses)
  `(lambda args
     (cond
      ,@(map (lambda (clause)
               (let ((formals (car clause))
                     (body (cdr clause)))
                 (if (list? formals)
                     `((= (length args) ,(length formals))
                       (apply (lambda ,formals ,@body) args))
                     `((>= (length args) ,(required-count formals))
                       (apply (lambda ,formals ,@body) args)))))
             clauses)
      (else (error "case-lambda: no matching clause")))))

; --- records ---------------------------------------------------------

(define-macro (define-record-type type-name ctor-spec pred-name . field-specs)
  (let* ((ctor-name (car ctor-spec))
         (ctor-args (cdr ctor-spec))
         (field-names (map car field-specs))
         (index (lambda (f)
                  (let loop ((l field-names) (i 1))
                    (cond ((null? l)
                           (error "define-record-type: unknown field" f))
                          ((eq? (car l) f) i)
                          (else (loop (cdr l) (+ i 1))))))))
    `(begin
       (define ,ctor-name
         (lambda ,ctor-args
           (let ((r (make-vector ,(+ 1 (length field-names)) #f)))
             (vector-set! r 0 ',type-name)
             ,@(map (lambda (a) `(vector-set! r ,(index a) ,a)) ctor-args)
             r)))
       (define (,pred-name x)
         (and (vector? x)
              (> (vector-length x) 0)
              (eq? (vector-ref x 0) ',type-name)))
       ,@(map (lambda (fs)
                (let ((fname (car fs))
                      (acc (cadr fs))
                      (mod (if (pair? (cdr (cdr fs))) (car (cdr (cdr fs))) #f)))
                  `(begin
                     (define (,acc x) (vector-ref x ,(index fname)))
                     ,@(if mod
                           `((define (,mod x v)
                               (vector-set! x ,(index fname) v)))
                           '()))))
              field-specs))))

; --- cond-expand -----------------------------------------------------

(define (feature-requirement? req)
  (cond ((symbol? req) (and (memq req (features)) #t))
        ((pair? req)
         (case (car req)
           ((and) (let loop ((l (cdr req)))
                    (or (null? l)
                        (and (feature-requirement? (car l)) (loop (cdr l))))))
           ((or) (let loop ((l (cdr req)))
                   (and (not (null? l))
                        (or (feature-requirement? (car l)) (loop (cdr l))))))
           ((not) (not (feature-requirement? (car (cdr req)))))
           ((library) #t)
           (else #f)))
        (else #f)))

(define-macro (cond-expand . clauses)
  (let loop ((cs clauses))
    (cond ((null? cs) `(begin))
          ((eq? (car (car cs)) 'else) `(begin ,@(cdr (car cs))))
          ((feature-requirement? (car (car cs))) `(begin ,@(cdr (car cs))))
          (else (loop (cdr cs))))))

; Example: uncomment to run a script at boot
; (load "main.scm")
