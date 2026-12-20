# Hardware reference

All hardware access is exposed as ordinary Scheme procedures.  Pin numbers are
the ESP8266 GPIO numbers (not the NodeMCU `Dn` labels): `D0 = 16`, `D1 = 5`,
`D2 = 4`, `D3 = 0`, `D4 = 2`, `D5 = 14`, `D6 = 12`, `D7 = 13`, `D8 = 15`,
`D9 = 3`, `D10 = 1`.

## System

| Procedure | Description |
|---|---|
| `(chip-id)` | 32-bit chip id |
| `(sdk-version)` | SDK version string |
| `(flash-size)` | flash size in bytes |
| `(flash-id)` | SPI flash id |
| `(free-heap)` | SDK free heap in bytes |
| `(heap-stats)` | `(scheme-free scheme-total gc-count sdk-free stack-high-water)` |
| `(reset)` | reboot the chip |
| `(reset-reason)` | `power-on`, `wdt`, `exception`, `soft-wdt`, `soft-reset`, `deep-sleep`, `external`, `unknown` |
| `(deep-sleep us)` | enter deep sleep for `us` microseconds (GPIO16 must be wired to reset) |
| `(light-sleep us)` | Wi-Fi light sleep for `us` microseconds (keeps RAM, pauses the radio) |
| `(rtc-ref n)` / `(rtc-set! n v)` | 4-byte RTC memory slot, `n` = 0..63 (survives deep sleep) |
| `(cpu-freq)` / `(cpu-freq! 80|160)` | get/set CPU clock |
| `(uptime-ms)` | milliseconds since boot |
| `(delay ms)` | sleep (yields to FreeRTOS and other Scheme tasks) |
| `(delay-us us)` | busy-wait microseconds |
| `(watchdog-feed)` / `(watchdog-stop)` / `(watchdog-restart)` | control the hardware watchdog |

## GPIO

```scheme
(pin-mode 2 'output)          ; 'input, 'output, 'input-pullup
(pin-write 2 #t)
(pin-read 2)                 ; => #t / #f
(pin-toggle 2)

; interrupts: edge is 'rising, 'falling, 'any, 'low or 'high
(pin-on-irq 4 'falling (lambda (pin) (display "pressed\n")))
(pin-off-irq 4)
```

Interrupt callbacks run in the Scheme task when events are serviced (the REPL
services them while idle; long-running programs can call `(service-events)`).
GPIO16 supports input/output but not interrupts.

## ADC

`(adc-read)` returns the raw 10-bit value (0..1023) of the single ADC input
(`A0`), `(adc-mv)` returns an approximate millivolt value assuming the NodeMCU
0..3.3 V divider.

## PWM

The SDK provides 8 software PWM channels.  Initialize once with the pins to
use, then set duties (0..1023):

```scheme
(pwm-init 1000 14 12)   ; 1 kHz on GPIO14 and GPIO12 (channels 0 and 1)
(pwm-set 0 512)        ; 50% on channel 0
(pwm-duty 0)           ; => 512
(pwm-period 2000)      ; 500 Hz
(pwm-stop)
```

## Timers and events

```scheme
(after 500 (lambda () (display "once\n")))    ; => handle
(define t (every 1000 (lambda () (pin-toggle 2))))
(cancel-timer t)
(service-events)                             ; run pending callbacks
(events-dropped)                             ; callbacks lost to a full queue
```

The FreeRTOS tick is 10 ms, so timer resolution is one tick.  Callbacks are
executed by the Scheme task, never from the timer or interrupt context.

The evaluator services pending events (and feeds the watchdog) at safe
points every few thousand evaluation steps, so timers and GPIO interrupts
also run during long computations.  `Ctrl-C` on the console interrupts a
runaway evaluation.

## Concurrency

Scheme code can run in several cooperating FreeRTOS tasks.  A global
interpreter lock serializes access to the Scheme heap, and the collector
scans the stacks of blocked tasks, so all tasks share one object space.

```scheme
(spawn (lambda ()                    ; => task id, or #f when out of memory
         (do ((i 0 (+ i 1))) ((= i 5))
           (display "worker\n")
           (task-sleep 200))))

(task-yield)      ; let another ready task run
(task-sleep 100)  ; sleep, releasing the interpreter lock
(task-id)         ; 0 = REPL task
(task-count)      ; live Scheme tasks
```

Tasks are preempted cooperatively at evaluation safe points, on `delay`,
and while the console waits for input.  A long-running C primitive can
still hold the lock; keep such calls short.  Each worker has a smaller C
stack than the REPL task, so deep recursion inside a worker hits the
recursion limit earlier.

## Files (SPIFFS)

The `SPIFFS` partition is `0x100000..0x3F0000` (~3 MB).  Paths are flat; a
leading `/` is accepted and ignored.

```scheme
(open-input-file "main.scm")
(open-output-file "log.txt")           ; optional second arg: #t to append
(close-port p)
(file-exists? "main.scm")
(delete-file "old.scm")
(rename-file "a.scm" "b.scm")
(file-size "main.scm")
(list-directory)                       ; => (("name" size) ...)
```

The usual port procedures (`read`, `read-line`, `write`, `display`, ...) work
on file ports.

## Wi-Fi (lazy)

The radio is only brought up when a Wi-Fi procedure is first used.

```scheme
(wifi-mode 'station)                  ; 'station, 'ap, 'ap+station, 'off
(wifi-connect "ssid" "password")      ; optional timeout ms; => ip or #f
(wifi-status)                        ; idle/connecting/got-ip/...
(wifi-ip)                            ; "192.168.1.42" or #f
(wifi-scan)                          ; ((ssid rssi channel) ...)
(wifi-disconnect)
(wifi-ap-start "lisp8266" "secret")   ; => ap ip
(wifi-hostname "lisp8266")
(wifi-mac)                           ; "aa:bb:cc:dd:ee:ff"
(wifi-on-event (lambda (code) ...))   ; SDK system event codes
(wifi-off-event)
```

## Network (lwIP sockets)

```scheme
(define fd (tcp-connect "example.com" 80))     ; => fd or #f
(socket-write fd "GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
(socket-read fd 256 1000)                     ; max bytes, timeout ms
(socket-read fd)                             ; => string or #<eof>
(socket-close fd)

(define srv (tcp-listen 8080))
(define c (tcp-accept srv))                   ; blocks until a client connects
(socket-write c "hello\r\n")
(socket-close c)

(define u (udp-open))
(udp-send u "192.168.1.10" 9000 "ping")
(udp-recv u)                                 ; => ("data" "ip" port)

(dns-resolve "example.com")                   ; => "93.184.216.34"
```

`socket-read` returns `#<eof>` when the peer closes the connection and `#f` on
timeout or error.
