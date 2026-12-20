/*
 * esp_runtime.h - internal interfaces between the ESP8266 bindings.
 */
#ifndef ESP_RUNTIME_H
#define ESP_RUNTIME_H

#include <stdint.h>

/* console (UART0) */
void esp_console_init(uint32_t baud);
int esp_console_getc(void);
int esp_console_getc_timeout(int ms);
int esp_console_getc_blocking(void);
void esp_console_putc(int c);
void esp_console_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void esp_break_clear(void);

/* filesystem */
int esp_fs_init(void);

/* event queue shared by ISRs, timer and wifi callbacks */
enum {
    EV_GPIO = 0,
    EV_TIMER,
    EV_WIFI,
    EV_MAX
};
typedef void (*esp_event_handler)(int arg, int arg2);
void esp_events_init(void);
void esp_event_register(int type, esp_event_handler handler);
void esp_event_post(int type, int arg, int arg2);
void esp_event_post_isr(int type, int arg, int arg2);
void esp_events_pump(void);

/* pin mux helper (gpio.c) */
void esp_pin_mux(int pin, uint32_t *mux, uint32_t *func);

/* module init */
void hw_system_init(void);
void hw_gpio_init(void);
void hw_adc_init(void);
void hw_pwm_init(void);
void hw_timer_init(void);
void hw_wifi_init(void);
void hw_net_init(void);
void hw_tasks_init(void);

/* concurrency (GIL + FreeRTOS tasks) */
void esp_tasks_init(void);
void esp_tasks_yield(void);
void esp_tasks_sleep(int ms);
int esp_tasks_active(void);

/* dispatchers (called from the event pump in the Scheme task) */
void hw_gpio_dispatch(int pin, int arg2);
void hw_timer_dispatch(int id, int arg2);
void hw_wifi_dispatch(int event, int arg2);

/* REPL */
void esp_repl(void);
void esp_boot_fs(void);

/* Exported by libpp but missing from the SDK headers. */
void system_soft_wdt_feed(void);
void system_soft_wdt_stop(void);
void system_soft_wdt_restart(void);

#endif
