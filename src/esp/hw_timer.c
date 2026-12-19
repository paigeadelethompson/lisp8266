/*
 * hw_timer.c - one-shot and repeating timers backed by FreeRTOS timers.
 *
 * Timer callbacks run in the timer service task, so they only post an
 * event; the Scheme procedure runs later in the Scheme task.
 */
#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"

#define MAX_TIMERS 8

static xTimerHandle timer_handles[MAX_TIMERS];
static value timer_procs[MAX_TIMERS];

static void timer_cb(xTimerHandle t)
{
    int id = (int)(intptr_t)pvTimerGetTimerID(t);
    esp_event_post(EV_TIMER, id, 0);
}

void hw_timer_dispatch(int id, int arg2)
{
    (void)arg2;
    if (id < 0 || id >= MAX_TIMERS)
        return;
    value proc = timer_procs[id];
    if (proc != S_FALSE)
        lisp_apply(proc, S_NIL);
}

static portTickType ms_to_ticks(int ms)
{
    portTickType ticks = (portTickType)(((unsigned)ms * configTICK_RATE_HZ + 999) / 1000);
    return ticks ? ticks : 1;
}

static int ms_arg(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected milliseconds", who);
    int ms = (int)FIXNUM_VAL(v);
    if (ms <= 0)
        lisp_error("%s: milliseconds must be positive", who);
    return ms;
}

static value make_timer(value args, int repeat)
{
    int ms = ms_arg(CAR(args), repeat ? "every" : "after");
    value proc = CAR(CDR(args));
    if (!IS_PTR(proc) || (VTYPE(proc) != T_CLOSURE && VTYPE(proc) != T_PRIMITIVE))
        lisp_error("%s: expected a procedure", repeat ? "every" : "after");

    int id = -1;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (timer_procs[i] == S_FALSE) {
            id = i;
            break;
        }
    }
    if (id < 0)
        lisp_error("%s: too many active timers", repeat ? "every" : "after");

    xTimerHandle t = xTimerCreate((const signed char *)"lisp",
                                  ms_to_ticks(ms), repeat ? pdTRUE : pdFALSE,
                                  (void *)(intptr_t)id, timer_cb);
    if (!t)
        lisp_error("%s: cannot create timer", repeat ? "every" : "after");
    timer_handles[id] = t;
    timer_procs[id] = proc;
    xTimerStart(t, 0);
    return FIXNUM(id);
}

static value prim_after(value args)
{
    return make_timer(args, 0);
}

static value prim_every(value args)
{
    return make_timer(args, 1);
}

static value prim_cancel_timer(value args)
{
    value v = CAR(args);
    if (!IS_FIXNUM(v))
        lisp_error("cancel-timer: expected a timer handle");
    int id = (int)FIXNUM_VAL(v);
    if (id < 0 || id >= MAX_TIMERS || timer_procs[id] == S_FALSE)
        return S_FALSE;
    xTimerStop(timer_handles[id], 0);
    xTimerDelete(timer_handles[id], 0);
    timer_procs[id] = S_FALSE;
    return S_TRUE;
}

static const LispPrim timer_prims[] = {
    { "after", prim_after, 2, 2 },
    { "every", prim_every, 2, 2 },
    { "cancel-timer", prim_cancel_timer, 1, 1 },
};

void hw_timer_init(void)
{
    for (int i = 0; i < MAX_TIMERS; i++)
        timer_procs[i] = S_FALSE;
    lisp_gc_add_root(timer_procs, sizeof(timer_procs));

    esp_event_register(EV_TIMER, hw_timer_dispatch);
    lisp_define_prims(timer_prims, sizeof(timer_prims) / sizeof(timer_prims[0]));
}
