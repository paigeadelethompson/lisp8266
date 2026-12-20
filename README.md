# Lisp8266

A self-contained Scheme runtime for the ESP8266 (Lolin NodeMCU V3), built on
FreeRTOS via the ESP8266 RTOS SDK. It runs as an interactive REPL over the USB
serial port, can execute script files stored on SPIFFS, and exposes the chip's
hardware and networking capabilities as Scheme procedures.

## Target hardware

| | |
|---|---|
| Board | Lolin NodeMCU V3 (ESP-12E/F module) |
| MCU | ESP8266EX, 80/160 MHz, 32-bit Xtensa L106 |
| Flash | 4 MB |
| RAM | 80 KB user data RAM |
| Console | UART0 via the CH340 USB-serial bridge, 115200 8N1 |
| Framework | ESP8266 RTOS SDK 1.5 (FreeRTOS) |

The board has no native USB: the USB connector is a USB-UART bridge, so the
interactive shell is a REPL on UART0.

## Quick start

Requirements: [PlatformIO](https://platformio.org/) and esptool.

```sh
# build firmware
pio run -e lolinv3

# flash: put the board in download mode first
#   1. hold BOOT (GPIO0)
#   2. tap RST/EN, release it
#   3. keep holding BOOT while flashing
esptool.py --port /dev/cuaU1 --baud 115200 --before no_reset write_flash \
  --flash_mode dio --flash_size 4MB \
  0x0 .pio/build/lolinv3/firmware.bin \
  0x20000 .pio/build/lolinv3/firmware.bin.irom0text.bin

# open the REPL
pio device monitor -b 115200 --port /dev/cuaU1
```

The board's auto-reset circuit does not latch reliably on every host, so
`pio run -e lolinv3 -t upload` may fail to connect; holding BOOT and using
`--before no_reset` as above works. (On this machine esptool lives at
`~/.platformio/packages/tool-esptoolpy/esptool.py` and runs with
`~/.platformio/penv/bin/python`.)

At boot the runtime:

1. mounts SPIFFS and starts the Scheme task,
2. loads the embedded boot library,
3. loads `init.scm` from SPIFFS if it exists,
4. starts the REPL.

Wi-Fi is lazily initialized: the radio is only brought up when the first
`wifi-*` or socket procedure is used, leaving maximum heap for the
interpreter.

## REPL

```
lisp> (define (square x) (* x x))
lisp> (square 12)
144
lisp> (pin-mode 2 'output)
lisp> (pin-write 2 #t)
lisp> (after 500 (lambda () (pin-write 2 #f) (display "tick\n")))
```

Keys: `Ctrl-C` aborts the current input, `Enter` submits, the prompt continues
with `....>` when a datum is incomplete (multi-line expressions and pasted
code work), `Up`/`Down` recall history, `Ctrl-L` clears the screen.

REPL meta-commands start with `,`:

```
,help          list meta-commands
,load FILE     load a Scheme file
,gc            run a garbage collection
,heap          print heap statistics
,files         list SPIFFS files
,reset         reboot the board
```

## Files and scripts

The SPIFFS partition (`0x100000..0x3F0000`, ~3 MB) holds Scheme source files.
Files can be created from the REPL with the ordinary port procedures:

```scheme
(define p (open-output-file "main.scm"))
(display "(define (hello) (display \"hello from SPIFFS\"))" p)
(close-port p)

(load "main.scm")
(hello)
```

`init.scm` in SPIFFS is loaded automatically at boot. The repository's
`data/init.scm` is an extended standard library; install it by pasting it into
the REPL or writing it to `init.scm` from the REPL. (PlatformIO's
`uploadfs` target is broken for the RTOS SDK framework in this platform
version, and a serial file uploader is on the roadmap.)

## Scheme dialect

An R7RS-small-style Scheme with proper tail calls, closures, the
`let`-family forms (`let`, `let*`, `letrec`, `letrec*`, `let-values`),
`cond`/`case`/`do`, quasiquotation, `define-macro` and `syntax-rules`,
`guard`/`raise`, full re-entrant `call/cc`, `dynamic-wind`, multiple
values, promises, records, parameter objects, string/bytevector/file/console
ports, and exact/inexact numbers. See
[docs/scheme.md](docs/scheme.md) for the supported subset and the known
deviations (no bignums/rationals, byte strings).

### Feature switches

Optional subsystems are enabled per image in `platformio.ini` with
`-D LISP_FEATURE_...` (defaults live in `src/lisp/features.h`): the hardware
modules `WIFI`, `NET`, `GPIO`, `ADC`, `PWM`, `FS`, and the math features
`TRANSCENDENTAL`, `EXACT_DIVISION`, `RATIONALIZE`, `COMPLEX`. Disabled code is
left out of the build, not deleted, and `(features)` reports what is enabled so
Scheme code can `cond-expand` on it. Timers, concurrency and the core language
are always present.

## Hardware API

Hardware access is exposed as ordinary Scheme procedures, so everything
composes with the language:

```
System    (chip-id) (sdk-version) (heap-stats) (gc) (reset) (deep-sleep us)
          (light-sleep us) (rtc-ref n) (rtc-set! n v) (cpu-freq 160)
          (delay ms) (delay-us us) (watchdog-feed)
GPIO      (pin-mode p 'output) (pin-write p v) (pin-read p) (pin-toggle p)
          (pin-on-irq p 'rising proc) (pin-off-irq p)
ADC       (adc-read) (adc-mv)
PWM       (pwm-init freq pin ...) (pwm-set ch duty) (pwm-duty ch) (pwm-stop)
Timers    (after ms thunk) (every ms thunk) (cancel-timer h) (service-events)
Tasks     (spawn thunk) (task-yield) (task-sleep ms) (task-id) (task-count)
Files     (file-exists? p) (open-input-file p) (open-output-file p)
          (delete-file p) (rename-file a b) (file-size p) (list-directory [p])
Wi-Fi     (wifi-mode 'station) (wifi-connect "ssid" "pass") (wifi-disconnect)
          (wifi-status) (wifi-ip) (wifi-scan) (wifi-ap-start "ssid" "pass")
          (wifi-hostname "name") (wifi-mac) (wifi-on-event proc)
Network   (tcp-connect host port) (tcp-listen port) (tcp-accept srv)
          (socket-read s [max] [timeout]) (socket-write s str) (socket-close s)
          (udp-open) (udp-send s host port str) (udp-recv s [max] [timeout])
          (dns-resolve host)
```

See [docs/hardware.md](docs/hardware.md) for the full reference with examples.

## Memory

The ESP8266 has 80 KB of data RAM shared by the SDK, Wi-Fi stack, FreeRTOS and
the interpreter. Lisp8266 allocates a single fixed heap for Scheme objects at
startup and never calls `malloc` from the interpreter afterwards. On the
device, the current build uses:

- static RAM: 43,939 bytes (53.6% of 81,920)
- Scheme heap: 5,888 words (23,552 bytes)
- remaining SDK heap after boot: ~8 KB (available to Wi-Fi when it is enabled)

Large read-only tables (boot library source, primitive tables) are placed in
flash. The heap size is chosen at boot from the available SDK heap;
`(heap-stats)` reports both heaps at runtime.

## Project layout

```
platformio.ini        build environments (device + native tests)
ld/                   custom linker script (app < 1 MB, flash-sized irom)
src/main.c            user_init, FreeRTOS task setup, boot sequence
src/lisp/             portable Scheme core (objects, GC, reader, eval, prims)
src/esp/              ESP8266 bindings (console, GPIO, ADC, PWM, timers,
                      filesystem, Wi-Fi, sockets, REPL)
src/native/           host platform layer + test runner
src/boot/             boot library embedded in the firmware
data/                 Scheme library and examples for SPIFFS
docs/                 language and hardware reference
```

## Development

```sh
# host-side unit tests (no board needed) - 538 checks
pio run -e native && .pio/build/native/program

# run a Scheme file on the host
.pio/build/native/program data/init.scm

# firmware build
pio run -e lolinv3
```

## Status

Verified on hardware: REPL over UART with interrupt-driven RX and Ctrl-C
break, SPIFFS file I/O, the Scheme core (interpreter, GC, hygienic
`syntax-rules`, error handling with source locations and backtraces, full
re-entrant `call/cc` and `dynamic-wind`, recoverable heap exhaustion,
concurrency via `spawn`), timers, and the host test suite.

Implemented but not yet validated on hardware: GPIO/interrupts, ADC, PWM,
Wi-Fi station/AP/scan, TCP/UDP sockets, DNS, watchdog primitives, light
sleep.

Not implemented yet: TLS, HTTP, mDNS, OTA updates, ESP-NOW, SmartConfig,
SD card support.
