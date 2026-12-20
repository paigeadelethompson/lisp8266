/*
 * config.h - build-time configuration for the Lisp8266 runtime.
 */
#ifndef LISP_CONFIG_H
#define LISP_CONFIG_H

/* Default Scheme heap size in words (one word = sizeof(value)). */
#ifndef LISP_HEAP_WORDS_DEFAULT
#define LISP_HEAP_WORDS_DEFAULT 4096
#endif

/* Maximum nesting depth of the C evaluator (guards the small task stack). */
#ifndef LISP_MAX_DEPTH
#define LISP_MAX_DEPTH 96
#endif

/* Interning table buckets. */
#define LISP_SYM_BUCKETS 256

/* Free-list classes for the allocator: exact sizes 2..33 words + large. */
#define LISP_SMALL_MAX 33
#define LISP_FREE_CLASSES (LISP_SMALL_MAX - 1) /* sizes 2..33 -> 32 classes, index 32 = large */

/* Registered conservative root regions (hardware callbacks, event queues...). */
#define LISP_MAX_ROOT_REGIONS 24

/* Words kept aside so raising and unwinding an error never runs out of
 * memory, even when the collector cannot reclaim the abandoned computation. */
#define LISP_EMERGENCY_WORDS 64

/* Fixed value root slots. */
#define LISP_ROOT_VALUES 48

/* SPIFFS partition. Must match ld/eagle.app.v6.ld (_SPIFFS_* symbols). */
#ifndef SPIFFS_BASE
#define SPIFFS_BASE 0x100000
#endif
#ifndef SPIFFS_SIZE
#define SPIFFS_SIZE 0x2F0000
#endif
#define SPIFFS_PAGE_SIZE 256
#define SPIFFS_BLOCK_SIZE 8192

#endif
