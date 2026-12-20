/*
 * hw_system.c - chip, heap, reset, sleep, RTC memory and clock primitives.
 */
#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"

static value prim_chip_id(value args)
{
    (void)args;
    return make_integer((int64_t)system_get_chip_id());
}

static value prim_sdk_version(value args)
{
    (void)args;
    return make_string_cstr(system_get_sdk_version());
}

static value prim_free_heap(value args)
{
    (void)args;
    return make_integer((int64_t)system_get_free_heap_size());
}

static value prim_heap_stats(value args)
{
    (void)args;
    value l = S_NIL;
    l = cons(make_integer((int64_t)uxTaskGetStackHighWaterMark(
                              xTaskGetCurrentTaskHandle())), l);
    l = cons(make_integer((int64_t)system_get_free_heap_size()), l);
    l = cons(make_integer((int64_t)L.gc_count), l);
    l = cons(make_integer((int64_t)L.heap_words), l);
    l = cons(make_integer((int64_t)L.free_words), l);
    return l;
}

static value prim_wdt_feed(value args)
{
    (void)args;
    system_soft_wdt_feed();
    return S_VOID;
}

static value prim_wdt_stop(value args)
{
    (void)args;
    system_soft_wdt_stop();
    return S_VOID;
}

static value prim_wdt_restart(value args)
{
    (void)args;
    system_soft_wdt_restart();
    return S_VOID;
}

static value prim_reset(value args)
{
    (void)args;
    system_restart();
    return S_VOID;
}

static value prim_deep_sleep(value args)
{
    int64_t us = 0;
    value v = CAR(args);
    if (IS_FIXNUM(v)) us = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER) us = INT_VAL(v);
    else lisp_error("deep-sleep: expected an integer number of microseconds");
    if (us < 0 || us > 0xFFFFFFFFLL)
        lisp_error("deep-sleep: out of range");
    system_deep_sleep((uint32_t)us);
    return S_VOID;
}

static int rtc_index(value v)
{
    int64_t i = 0;
    if (IS_FIXNUM(v)) i = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER) i = INT_VAL(v);
    else lisp_error("rtc: expected an integer index");
    if (i < 0 || i > 63)
        lisp_error("rtc: index must be 0..63");
    return (int)i;
}

static value prim_rtc_ref(value args)
{
    uint32_t v = 0;
    int idx = rtc_index(CAR(args));
    system_rtc_mem_read((uint8)(64 + idx), &v, 4);
    return make_integer((int64_t)(int32_t)v);
}

static value prim_rtc_set(value args)
{
    int idx = rtc_index(CAR(args));
    value val = CAR(CDR(args));
    int64_t n;
    if (IS_FIXNUM(val)) n = FIXNUM_VAL(val);
    else if (IS_PTR(val) && VTYPE(val) == T_INTEGER) n = INT_VAL(val);
    else lisp_error("rtc-set!: expected an integer");
    uint32_t v = (uint32_t)n;
    system_rtc_mem_write((uint8)(64 + idx), &v, 4);
    return S_VOID;
}

static value prim_reset_reason(value args)
{
    (void)args;
    struct rst_info *info = system_get_rst_info();
    const char *name = "unknown";
    if (info) {
        switch (info->reason) {
        case REASON_DEFAULT_RST: name = "power-on"; break;
        case REASON_WDT_RST: name = "wdt"; break;
        case REASON_EXCEPTION_RST: name = "exception"; break;
        case REASON_SOFT_WDT_RST: name = "soft-wdt"; break;
        case REASON_SOFT_RESTART: name = "soft-reset"; break;
        case REASON_DEEP_SLEEP_AWAKE: name = "deep-sleep"; break;
        case REASON_EXT_SYS_RST: name = "external"; break;
        default: break;
        }
    }
    return lisp_intern(name);
}

static value prim_cpu_freq(value args)
{
    (void)args;
    return FIXNUM(system_get_cpu_freq());
}

static value prim_cpu_freq_set(value args)
{
    int64_t f = 0;
    value v = CAR(args);
    if (IS_FIXNUM(v)) f = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER) f = INT_VAL(v);
    else lisp_error("cpu-freq!: expected an integer");
    if (f != 80 && f != 160)
        lisp_error("cpu-freq!: only 80 or 160 MHz");
    system_update_cpu_freq((uint8)f);
    return FIXNUM(system_get_cpu_freq());
}

static value prim_uptime_ms(value args)
{
    (void)args;
    return make_integer((int64_t)(system_get_time() / 1000));
}

static value prim_flash_size(value args)
{
    (void)args;
    uint32_t bytes;
    switch (system_get_flash_size_map()) {
    case FLASH_SIZE_4M_MAP_256_256: bytes = 512 * 1024; break;
    case FLASH_SIZE_2M: bytes = 256 * 1024; break;
    case FLASH_SIZE_8M_MAP_512_512: bytes = 1024 * 1024; break;
    case FLASH_SIZE_16M_MAP_512_512:
    case FLASH_SIZE_16M_MAP_1024_1024: bytes = 2 * 1024 * 1024; break;
    case FLASH_SIZE_32M_MAP_512_512:
    case FLASH_SIZE_32M_MAP_1024_1024:
    case FLASH_SIZE_32M_MAP_2048_2048: bytes = 4 * 1024 * 1024; break;
    case FLASH_SIZE_64M_MAP_1024_1024: bytes = 8 * 1024 * 1024; break;
    case FLASH_SIZE_128M_MAP_1024_1024: bytes = 16 * 1024 * 1024; break;
    default: bytes = 0; break;
    }
    return make_integer((int64_t)bytes);
}

static value prim_flash_id(value args)
{
    (void)args;
    return make_integer((int64_t)spi_flash_get_id());
}

static value prim_delay_ms(value args)
{
    int64_t ms = 0;
    value v = CAR(args);
    if (IS_FIXNUM(v)) ms = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER) ms = INT_VAL(v);
    else lisp_error("delay: expected an integer number of milliseconds");
    if (ms < 0)
        lisp_error("delay: negative delay");
    esp_tasks_sleep((int)ms);
    return S_VOID;
}

static value prim_light_sleep(value args)
{
    int64_t us = 0;
    value v = CAR(args);
    if (IS_FIXNUM(v)) us = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER) us = INT_VAL(v);
    else lisp_error("light-sleep: expected microseconds");
    if (us <= 0 || us > 0xFFFFFFF)
        lisp_error("light-sleep: out of range");
    wifi_fpm_open();
    wifi_fpm_set_sleep_type(LIGHT_SLEEP_T);
    wifi_fpm_do_sleep((uint32_t)us);
    wifi_fpm_close();
    return S_VOID;
}

static value prim_delay_us(value args)
{
    int64_t us = 0;
    value v = CAR(args);
    if (IS_FIXNUM(v)) us = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER) us = INT_VAL(v);
    else lisp_error("delay-us: expected an integer number of microseconds");
    while (us > 0) {
        uint32_t chunk = us > 60000 ? 60000 : (uint32_t)us;
        os_delay_us((uint16)chunk);
        us -= chunk;
    }
    return S_VOID;
}

static const LispPrim system_prims[] = {
    { "chip-id", prim_chip_id, 0, 0 },
    { "sdk-version", prim_sdk_version, 0, 0 },
    { "free-heap", prim_free_heap, 0, 0 },
    { "heap-stats", prim_heap_stats, 0, 0 },
    { "reset", prim_reset, 0, 0 },
    { "deep-sleep", prim_deep_sleep, 1, 1 },
    { "rtc-ref", prim_rtc_ref, 1, 1 },
    { "rtc-set!", prim_rtc_set, 2, 2 },
    { "reset-reason", prim_reset_reason, 0, 0 },
    { "cpu-freq", prim_cpu_freq, 0, 0 },
    { "cpu-freq!", prim_cpu_freq_set, 1, 1 },
    { "uptime-ms", prim_uptime_ms, 0, 0 },
    { "flash-size", prim_flash_size, 0, 0 },
    { "flash-id", prim_flash_id, 0, 0 },
    { "delay", prim_delay_ms, 1, 1 },
    { "delay-us", prim_delay_us, 1, 1 },
    { "light-sleep", prim_light_sleep, 1, 1 },
    { "watchdog-feed", prim_wdt_feed, 0, 0 },
    { "watchdog-stop", prim_wdt_stop, 0, 0 },
    { "watchdog-restart", prim_wdt_restart, 0, 0 },
};

void hw_system_init(void)
{
    lisp_define_prims(system_prims, sizeof(system_prims) / sizeof(system_prims[0]));
}
