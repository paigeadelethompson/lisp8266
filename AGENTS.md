# AGENTS.md

Guidance for agents working on Lisp8266, a Scheme runtime for the ESP8266.

## Project summary

- Target: Lolin NodeMCU V3 (ESP8266EX, 4 MB flash, 160 KB user RAM).
- Build system: PlatformIO. Device env `lolinv3`, host test env `native`.
- Framework: `esp8266-rtos-sdk` (ESP8266 RTOS SDK 1.5 / FreeRTOS 7.5).
- Language: C (gnu99). Scheme runs in FreeRTOS tasks serialized by a global
  interpreter lock (GIL): only the GIL owner touches the Scheme heap.
- The Scheme core in `src/lisp/` is portable C and must not include ESP headers.

## Build and test

```sh
pio run -e native && .pio/build/native/program   # host tests (must pass)
pio run -e lolinv3                              # firmware build (must compile)

# flashing (board must be in download mode: hold BOOT, tap RST, keep BOOT):
esptool.py --port /dev/cuaU1 --baud 115200 --before no_reset write_flash \
  --flash_mode dio --flash_size 4MB \
  0x0 .pio/build/lolinv3/firmware.bin \
  0x20000 .pio/build/lolinv3/firmware.bin.irom0text.bin

pio device monitor -b 115200 --port /dev/cuaU1   # serial REPL
```

- Do **not** add custom flashing scripts or utilities. Use esptool directly.
  The project owner explicitly removed such scripts; do not recreate them.
- Do not add files under `scripts/` for flashing or reset handling.
- The board auto-reset circuit does not latch reliably; `pio run -t upload`
  may fail to connect. Holding BOOT and using `--before no_reset` works.
- On this machine the serial device is `/dev/cuaU1` (CH340) and esptool is at
  `~/.platformio/packages/tool-esptoolpy/esptool.py`, run with
  `~/.platformio/penv/bin/python`.

Always run the native tests after interpreter changes and the device build
after hardware changes.

## Architecture

- `src/lisp/lisp.h` - value representation, object types, public API.
- `src/lisp/lisp.c` - heap allocator, symbols, context init.
- `src/lisp/gc.c` - mark-sweep GC with conservative stack scanning and a
  side mark bitmap.
- `src/lisp/reader.c`, `printer.c` - textual I/O.
- `src/lisp/eval.c` - the evaluator: an explicit-stack (CEK-style) machine
  with heap-allocated continuation frames, special forms, macro expansion,
  errors and continuations.
- `src/lisp/syntax.c` - `syntax-rules` pattern matching and template expansion.
- `src/lisp/prim.c` - core primitives and standard procedures.
- `src/lisp/port.c` - ports and file/console I/O through the platform layer.
- `src/esp/` - hardware bindings; each module registers primitives with
  `lisp_define_prim`.
- `src/esp/tasks.c` - concurrency: FreeRTOS tasks serialized by a global
  interpreter lock, with GC stack scanning for blocked tasks.
- `src/main.c` - `user_init`, FreeRTOS tasks, boot sequence.
- `src/boot/boot.c` - tiny boot library embedded in flash.
- `data/init.scm` - extended library, loaded from SPIFFS at boot if present.
- `src/native/` - host platform layer and test runner.
- `docs/` - Scheme dialect and hardware reference.

## Feature switches

Optional subsystems are gated in `src/lisp/features.h` with
`#if LISP_FEATURE_X` around both their definitions and their registration.
Everything is off by default; `platformio.ini` enables what an image wants.

- Hardware modules: `WIFI`, `NET`, `GPIO`, `ADC`, `PWM`, `FS`.
- Math: `TRANSCENDENTAL` (exp/log/trig/expt/sqrt), `EXACT_DIVISION`
  (quotient/remainder/modulo, floor/ and truncate/ families, gcd, lcm),
  `RATIONALIZE` (numerator, denominator, rationalize), `COMPLEX`
  (complex accessors for reals; error-raising stubs when off).

Timers, concurrency, the console/REPL and the core language are never gated.
`(features)` reports the enabled set so Scheme code can `cond-expand` on it,
and a disabled feature must never pull code or data into the image.

## Invariants

1. **Only the task holding the interpreter lock (GIL) touches the Scheme
   heap.** ISRs, Wi-Fi callbacks and timer callbacks may only enqueue events
   or set flags.  A blocked Scheme task's stack is scanned by the collector;
   record its stack range (and spilled registers) before releasing the GIL.
2. **No `malloc` in the interpreter after init.** Use the fixed Scheme heap.
   C-side buffers are allocated at startup or use the SDK heap outside the
   interpreter (mark stack, SPIFFS buffers, task stacks).
3. **GC safety:** heap values held in C globals or static arrays must live in a
   region registered with `lisp_gc_add_root`. Locals are covered by
   conservative stack scanning. Every heap-object type that references other
   objects must be traced in `gc.c` (a missed field is a use-after-free).
4. **Flash layout:** the application lives below `0x100000`; SPIFFS is
   `0x100000..0x3F0000`, configured only in `src/lisp/config.h`. The custom
   linker script reserves the app/irom areas but deliberately contains no
   `_SPIFFS_*` symbols: PlatformIO's filesystem target parser is broken for
   non-Arduino frameworks. Do not re-add them.
5. Do not modify files under `~/.platformio` (SDK/framework packages); use the
   project's `ld/` and source overrides instead.
6. Keep the build warning-clean at `-Wall`.
7. Large const tables that are always present should use `LISP_FLASH` so they
   live in flash instead of DRAM.
8. **Machine frames are immutable once built.** Captured continuations are
   multi-shot and share frames, so a frame may never be mutated after it is
   linked into a chain. The machine registers live in `L.m` and are saved and
   restored by the task switch; while the machine allocates, the chain that
   must survive must be reachable from `L.m.kont` (or a C local).
9. **Raising an error must not need unbounded memory.** The unwind path draws
   on the emergency block (`L.reserve`, `LISP_EMERGENCY_WORDS`) only while
   `L.in_error` is set; normal code must never consume it, and unwinding must
   stay allocation-free whenever there are no winders to run.

## Conventions

- C: 4-space indent, `snake_case`, static functions when possible, no C++.
- Scheme API names use `kebab-case`; predicates end in `?`, mutators in `!`.
- Every new hardware primitive: register it, document it in
  `docs/hardware.md`, and add a smoke test or example when non-trivial.
- Error messages from primitives include the procedure name and expected
  argument types.
- Keep the boot library small: RAM in the Scheme heap is the scarcest
  resource. Prefer C primitives (flash-resident code) over Scheme definitions
  that are always loaded; put optional library code in `data/init.scm`.

## Plan mode

When running in Plan mode, plan files belong in `/home/sq/.opencode/plan`.
