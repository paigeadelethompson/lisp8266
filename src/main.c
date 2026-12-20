/*
 * main.c - ESP8266 entry point, FreeRTOS task setup and boot sequence.
 */
#include <stdlib.h>
#include <string.h>

#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lisp/lisp.h"
#include "lisp/features.h"
#include "esp/esp_runtime.h"

#define LISP_TASK_STACK_WORDS 1536
#define LISP_TASK_PRIORITY 5

uint32 user_rf_cal_sector_set(void)
{
    flash_size_map size_map = system_get_flash_size_map();
    uint32 rf_cal_sec = 0;
    switch (size_map) {
    case FLASH_SIZE_4M_MAP_256_256: rf_cal_sec = 128 - 5; break;
    case FLASH_SIZE_8M_MAP_512_512: rf_cal_sec = 256 - 5; break;
    case FLASH_SIZE_16M_MAP_512_512:
    case FLASH_SIZE_16M_MAP_1024_1024: rf_cal_sec = 512 - 5; break;
    case FLASH_SIZE_32M_MAP_512_512:
    case FLASH_SIZE_32M_MAP_1024_1024: rf_cal_sec = 1024 - 5; break;
    case FLASH_SIZE_64M_MAP_1024_1024: rf_cal_sec = 2048 - 5; break;
    case FLASH_SIZE_128M_MAP_1024_1024: rf_cal_sec = 4096 - 5; break;
    default: rf_cal_sec = 0; break;
    }
    return rf_cal_sec;
}

static void *alloc_scheme_heap(size_t *out_bytes)
{
    uint32_t free_heap = system_get_free_heap_size();
    size_t want = (size_t)LISP_HEAP_WORDS_DEFAULT * sizeof(value);
    const size_t reserve = 8000;

    /* leave room for the Wi-Fi stack and other SDK allocations */
    while (want > 4096 && free_heap < want + reserve)
        want -= 1024;

    void *p = NULL;
    while (want >= 4096) {
        p = malloc(want);
        if (p)
            break;
        want -= 1024;
    }
    *out_bytes = p ? want : 0;
    return p;
}

static void boot_library(void)
{
    LispHandler h;
    LispHandler *volatile prev = L.handlers;
    int volatile depth = L.eval_depth;
    value volatile winders = L.winders;

    h.prev = prev;
    h.depth = depth;
    h.winders = winders;
    L.handlers = &h;

    if (setjmp(h.jb) == 0) {
        lisp_load_string(lisp_boot_scm);
        esp_boot_fs();
        L.handlers = prev;
    } else {
        L.handlers = prev;
        L.eval_depth = depth;
        L.winders = winders;
        value err = L.raised;
        L.raised = S_UNDEF;
        esp_console_printf("boot error: ");
        lisp_write(err, L.cur_out, 1);
        esp_console_printf("\n");
    }
}

static void lisp_task(void *pv)
{
    (void)pv;
    char anchor;
    lisp_set_stack_top(&anchor);

    esp_console_init(115200);
    esp_console_printf("\n");
    esp_console_printf("Lisp8266 - Scheme on ESP8266\n");
    esp_console_printf("reset reason: %d | SDK %s | free heap %u\n",
                       system_get_rst_info() ? (int)system_get_rst_info()->reason : -1,
                       system_get_sdk_version(),
                       (unsigned)system_get_free_heap_size());

    size_t heap_bytes = 0;
    void *heap = alloc_scheme_heap(&heap_bytes);
    if (!heap) {
        esp_console_printf("fatal: no memory for the Scheme heap\n");
        vTaskDelete(NULL);
        return;
    }
    esp_console_printf("scheme heap: %u words (%u bytes) | free heap %u\n",
           (unsigned)(heap_bytes / sizeof(value)), (unsigned)heap_bytes,
           (unsigned)system_get_free_heap_size());

    lisp_init(heap, heap_bytes);
    lisp_core_init();
    lisp_eval_init();
    lisp_port_init();
    esp_tasks_init();

    esp_events_init();
#if LISP_FEATURE_FS
    esp_fs_init();
#endif
    hw_system_init();
#if LISP_FEATURE_GPIO
    hw_gpio_init();
#endif
#if LISP_FEATURE_ADC
    hw_adc_init();
#endif
#if LISP_FEATURE_PWM
    hw_pwm_init();
#endif
    hw_timer_init();
#if LISP_FEATURE_WIFI
    hw_wifi_init();
#endif
#if LISP_FEATURE_NET
    hw_net_init();
#endif
    hw_tasks_init();

    boot_library();
    esp_repl();
    vTaskDelete(NULL);
}

void user_init(void)
{
    xTaskCreate((void (*)(void *))lisp_task, (const signed char *)"lisp",
                LISP_TASK_STACK_WORDS, NULL, LISP_TASK_PRIORITY, NULL);
}
