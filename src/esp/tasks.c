/*
 * tasks.c - concurrency for Scheme: real FreeRTOS tasks serialized by a
 * global interpreter lock (GIL).
 *
 * Only the GIL owner touches the Scheme heap.  A task that blocks (yield,
 * sleep, console wait) saves its interpreter state (eval depth, handlers,
 * winders, ports, ...) and its stack position; the collector scans that
 * frozen stack range while the task is blocked.  The globals in L always
 * describe the currently running task.
 */
#include <string.h>

#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"

extern size_t xPortGetFreeHeapSize(void);

#define MAX_TASKS 4
#define TASK_STACK_WORDS 512
#define TASK_PRIORITY 5
#define TASK_MAX_DEPTH 24

typedef struct {
    int eval_depth;
    int eval_max_depth;
    LispHandler *handlers;
    value winders;
    value raised;
    value cur_in;
    value cur_out;
    value cur_err;
    void *stack_top;
    Machine m;      /* abstract machine registers */
    void *run;      /* innermost machine run on this task's C stack */
} TaskState;

typedef struct {
    xTaskHandle handle;
    void *stack_top;
    volatile void *block_sp;
    jmp_buf block_regs;
    volatile int regs_valid;
    volatile int active;
    TaskState state;
    value start_proc;
} SchemeTask;

static SchemeTask tasks[MAX_TASKS];
static int current_task;
static xSemaphoreHandle gil;
static int tasks_ready;

static void task_save(SchemeTask *t)
{
    t->state.eval_depth = L.eval_depth;
    t->state.eval_max_depth = L.eval_max_depth;
    t->state.handlers = L.handlers;
    t->state.winders = L.winders;
    t->state.raised = L.raised;
    t->state.m = L.m;
    t->state.run = L.run;
    t->state.cur_in = L.cur_in;
    t->state.cur_out = L.cur_out;
    t->state.cur_err = L.cur_err;
    t->state.stack_top = L.stack_top;
}

static void task_load(SchemeTask *t)
{
    L.eval_depth = t->state.eval_depth;
    L.eval_max_depth = t->state.eval_max_depth;
    L.handlers = t->state.handlers;
    L.winders = t->state.winders;
    L.raised = t->state.raised;
    L.m = t->state.m;
    L.run = t->state.run;
    L.cur_in = t->state.cur_in;
    L.cur_out = t->state.cur_out;
    L.cur_err = t->state.cur_err;
    L.stack_top = t->state.stack_top;
}

/* Block until the GIL is available, recording the stack for the GC. */
static void gil_acquire(SchemeTask *t)
{
    volatile value anchor;
    t->block_sp = (void *)&anchor;
    setjmp(t->block_regs);
    t->regs_valid = 1;
    xSemaphoreTake(gil, portMAX_DELAY);
    current_task = (int)(t - tasks);
    t->regs_valid = 0;
    t->block_sp = NULL;
    memset(t->block_regs, 0, sizeof(t->block_regs));
}

static void gil_leave(SchemeTask *t, portTickType sleep_ticks)
{
    task_save(t);
    volatile value anchor;
    t->block_sp = (void *)&anchor;
    setjmp(t->block_regs);
    t->regs_valid = 1;
    xSemaphoreGive(gil);
    if (sleep_ticks)
        vTaskDelay(sleep_ticks);
    xSemaphoreTake(gil, portMAX_DELAY);
    current_task = (int)(t - tasks);
    t->regs_valid = 0;
    t->block_sp = NULL;
    memset(t->block_regs, 0, sizeof(t->block_regs));
    task_load(t);
}

void esp_tasks_init(void)
{
    gil = xSemaphoreCreateMutex();
    if (!gil)
        return;
    memset(tasks, 0, sizeof(tasks));
    for (int i = 0; i < MAX_TASKS; i++)
        tasks[i].start_proc = S_FALSE;

    tasks[0].active = 1;
    tasks[0].stack_top = L.stack_top;
    tasks[0].state.stack_top = L.stack_top;
    tasks[0].state.eval_max_depth = L.eval_max_depth;
    tasks[0].state.cur_in = L.cur_in;
    tasks[0].state.cur_out = L.cur_out;
    tasks[0].state.cur_err = L.cur_err;
    tasks[0].state.winders = L.winders;
    tasks[0].state.raised = S_UNDEF;
    tasks[0].state.m.pending_reason = 0;
    current_task = 0;
    tasks_ready = 1;

    /* the GC scans TaskState values and spilled registers through this */
    lisp_gc_add_root(tasks, sizeof(tasks));

    /* the running task really owns the GIL */
    xSemaphoreTake(gil, portMAX_DELAY);
}

void esp_tasks_yield(void)
{
    if (!tasks_ready)
        return;
    gil_leave(&tasks[current_task], 0);
}

void esp_tasks_sleep(int ms)
{
    portTickType ticks = (portTickType)(((unsigned)ms * configTICK_RATE_HZ) / 1000 + 1);
    if (!tasks_ready) {
        vTaskDelay(ticks);
        return;
    }
    gil_leave(&tasks[current_task], ticks);
}

int esp_tasks_active(void)
{
    int n = 0;
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].active)
            n++;
    return n;
}

static void task_entry(void *pv)
{
    int id = (int)(intptr_t)pv;
    SchemeTask *t = &tasks[id];
    char anchor;
    t->stack_top = &anchor;
    t->state.stack_top = &anchor;

    gil_acquire(t);
    current_task = id;
    task_load(t);

    LispHandler h;
    LispHandler *prev = L.handlers;
    int depth = L.eval_depth;
    value winders = L.winders;
    h.prev = prev;
    h.depth = depth;
    h.winders = winders;
    L.handlers = &h;

    if (setjmp(h.jb) == 0) {
        lisp_apply(t->start_proc, S_NIL);
        L.handlers = prev;
    } else {
        L.handlers = prev;
        L.eval_depth = depth;
        L.winders = winders;
        value err = L.raised;
        L.raised = S_UNDEF;
        esp_console_printf("\r\ntask %d error: ", id);
        lisp_write(err, L.cur_err, 1);
        esp_console_putc('\n');
    }

    t->start_proc = S_FALSE;
    task_save(t);
    t->state.eval_depth = 0;
    t->state.handlers = NULL;
    t->state.winders = S_NIL;
    t->state.raised = S_UNDEF;
    memset(&t->state.m, 0, sizeof(t->state.m));
    t->state.run = NULL;
    t->state.cur_in = S_NIL;
    t->state.cur_out = S_NIL;
    t->state.cur_err = S_NIL;
    memset(t->block_regs, 0, sizeof(t->block_regs));
    t->active = 0;
    xSemaphoreGive(gil);
    vTaskDelete(NULL);
}

static value prim_spawn(value args)
{
    value thunk = CAR(args);
    if (!IS_PTR(thunk) || (VTYPE(thunk) != T_CLOSURE && VTYPE(thunk) != T_PRIMITIVE))
        lisp_error("spawn: expected a procedure");
    if (!tasks_ready)
        return S_FALSE;

    int id = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (!tasks[i].active) {
            id = i;
            break;
        }
    }
    if (id < 0)
        return S_FALSE;

    SchemeTask *t = &tasks[id];
    memset(&t->state, 0, sizeof(t->state));
    t->state.winders = S_NIL;
    t->state.raised = S_UNDEF;
    t->state.eval_max_depth = TASK_MAX_DEPTH;
    t->state.m.pending_reason = 0;
    t->state.run = NULL;
    t->state.cur_in = L.cur_in;
    t->state.cur_out = L.cur_out;
    t->state.cur_err = L.cur_err;
    t->start_proc = thunk;
    t->block_sp = NULL;
    t->regs_valid = 0;
    t->active = 1;

    if (xTaskCreate(task_entry, (const signed char *)"scheme",
                    TASK_STACK_WORDS, (void *)(intptr_t)id, TASK_PRIORITY,
                    &t->handle) != pdPASS) {
        esp_console_printf("spawn failed: stack %d words, free heap %u\n",
                           TASK_STACK_WORDS, (unsigned)xPortGetFreeHeapSize());
        t->active = 0;
        t->start_proc = S_FALSE;
        return S_FALSE;
    }
    return FIXNUM(id);
}

static value prim_task_yield(value args)
{
    (void)args;
    esp_tasks_yield();
    return S_VOID;
}

static value prim_task_sleep(value args)
{
    value v = CAR(args);
    if (!IS_FIXNUM(v) || FIXNUM_VAL(v) < 0)
        lisp_error("task-sleep: expected milliseconds");
    esp_tasks_sleep((int)FIXNUM_VAL(v));
    return S_VOID;
}

static value prim_task_id(value args)
{
    (void)args;
    return FIXNUM(tasks_ready ? current_task : 0);
}

static value prim_task_count(value args)
{
    (void)args;
    return FIXNUM(esp_tasks_active());
}

static const LispPrim task_prims[] LISP_FLASH = {
    { "spawn", prim_spawn, 1, 1 },
    { "task-yield", prim_task_yield, 0, 0 },
    { "task-sleep", prim_task_sleep, 1, 1 },
    { "task-id", prim_task_id, 0, 0 },
    { "task-count", prim_task_count, 0, 0 },
};

void hw_tasks_init(void)
{
    lisp_define_prims(task_prims, sizeof(task_prims) / sizeof(task_prims[0]));
}

/* Called by the collector: scan the frozen stacks of blocked Scheme tasks. */
void lisp_plat_gc_scan(void)
{
    if (!tasks_ready)
        return;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (i == current_task || !tasks[i].active)
            continue;
        if (tasks[i].block_sp && tasks[i].stack_top)
            lisp_gc_scan_stack_range((void *)tasks[i].block_sp,
                                     tasks[i].stack_top);
    }
}
