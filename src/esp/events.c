/*
 * events.c - fixed-size event queue between ISRs/callbacks and the Scheme
 * task.  ISRs never touch the Scheme heap; they only enqueue small records.
 */
#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"

#define EVQ_LEN 32

typedef struct {
    uint8_t type;
    int16_t arg;
    int16_t arg2;
} esp_event;

static xQueueHandle ev_queue;
static volatile uint32_t ev_dropped;
static esp_event_handler handlers[EV_MAX];

void esp_event_register(int type, esp_event_handler handler)
{
    if (type >= 0 && type < EV_MAX)
        handlers[type] = handler;
}

void esp_event_post(int type, int arg, int arg2)
{
    esp_event e;
    e.type = (uint8_t)type;
    e.arg = (int16_t)arg;
    e.arg2 = (int16_t)arg2;
    if (ev_queue && xQueueSend(ev_queue, &e, 0) != pdTRUE)
        ev_dropped++;
}

void esp_event_post_isr(int type, int arg, int arg2)
{
    esp_event e;
    portBASE_TYPE woken = pdFALSE;
    e.type = (uint8_t)type;
    e.arg = (int16_t)arg;
    e.arg2 = (int16_t)arg2;
    if (ev_queue && xQueueSendFromISR(ev_queue, &e, &woken) != pdTRUE)
        ev_dropped++;
    portEND_SWITCHING_ISR(woken);
}

void esp_events_pump(void)
{
    esp_event e;
    while (ev_queue && xQueueReceive(ev_queue, &e, 0) == pdTRUE) {
        if (e.type < EV_MAX && handlers[e.type])
            handlers[e.type](e.arg, e.arg2);
    }
}

static value prim_service_events(value args)
{
    (void)args;
    esp_events_pump();
    return S_VOID;
}

static value prim_events_dropped(value args)
{
    (void)args;
    return make_integer((int64_t)ev_dropped);
}

static const LispPrim event_prims[] LISP_FLASH = {
    { "service-events", prim_service_events, 0, 0 },
    { "events-dropped", prim_events_dropped, 0, 0 },
};

void esp_events_init(void)
{
    ev_queue = xQueueCreate(EVQ_LEN, sizeof(esp_event));
    for (int i = 0; i < EV_MAX; i++)
        handlers[i] = 0;
    lisp_define_prims(event_prims, sizeof(event_prims) / sizeof(event_prims[0]));
}
