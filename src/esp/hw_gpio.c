/*
 * hw_gpio.c - GPIO primitives, pin interrupts and the mux helper.
 */
#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gpio.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"
#include "lisp/features.h"

#if LISP_FEATURE_GPIO

static value gpio_procs[16];
static int gpio_irq_installed;

static const uint32_t pin_mux_reg[16] = {
    PERIPHS_IO_MUX_GPIO0_U, PERIPHS_IO_MUX_U0TXD_U,
    PERIPHS_IO_MUX_GPIO2_U, PERIPHS_IO_MUX_U0RXD_U,
    PERIPHS_IO_MUX_GPIO4_U, PERIPHS_IO_MUX_GPIO5_U,
    PERIPHS_IO_MUX_SD_CLK_U, PERIPHS_IO_MUX_SD_DATA0_U,
    PERIPHS_IO_MUX_SD_DATA1_U, PERIPHS_IO_MUX_SD_DATA2_U,
    PERIPHS_IO_MUX_SD_DATA3_U, PERIPHS_IO_MUX_SD_CMD_U,
    PERIPHS_IO_MUX_MTDI_U, PERIPHS_IO_MUX_MTCK_U,
    PERIPHS_IO_MUX_MTMS_U, PERIPHS_IO_MUX_MTDO_U,
};

static const uint8_t pin_func_val[16] = {
    FUNC_GPIO0, FUNC_GPIO1, FUNC_GPIO2, FUNC_GPIO3,
    FUNC_GPIO4, FUNC_GPIO5, FUNC_GPIO6, FUNC_GPIO7,
    FUNC_GPIO8, FUNC_GPIO9, FUNC_GPIO10, FUNC_GPIO11,
    FUNC_GPIO12, FUNC_GPIO13, FUNC_GPIO14, FUNC_GPIO15,
};

void esp_pin_mux(int pin, uint32_t *mux, uint32_t *func)
{
    if (pin < 0 || pin > 15)
        lisp_error("pin mux: pin must be 0..15");
    *mux = pin_mux_reg[pin];
    *func = pin_func_val[pin];
}

static int pin_arg(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected a pin number", who);
    int pin = (int)FIXNUM_VAL(v);
    if (pin < 0 || pin > 16)
        lisp_error("%s: pin must be 0..16", who);
    return pin;
}

static value sym_input, sym_output, sym_pullup, sym_rising, sym_falling,
    sym_any, sym_low, sym_high;

static value prim_pin_mode(value args)
{
    int pin = pin_arg(CAR(args), "pin-mode");
    value mode = CAR(CDR(args));
    int output = (mode == sym_output);
    int pullup = (mode == sym_pullup);

    if (!output && !pullup && mode != sym_input)
        lisp_error("pin-mode: expected 'input, 'output or 'input-pullup");

    if (pin == 16) {
        if (output)
            gpio16_output_conf();
        else
            gpio16_input_conf();
        return S_VOID;
    }

    PIN_FUNC_SELECT(pin_mux_reg[pin], pin_func_val[pin]);
    uint32 mask = 1u << pin;
    if (output)
        gpio_output_conf(0, 0, mask, 0);
    else
        gpio_output_conf(0, 0, 0, mask);

    if (pullup)
        PIN_PULLUP_EN(pin_mux_reg[pin]);
    else
        PIN_PULLUP_DIS(pin_mux_reg[pin]);
    return S_VOID;
}

static value prim_pin_write(value args)
{
    int pin = pin_arg(CAR(args), "pin-write");
    int v = TRUTHY(CAR(CDR(args))) ? 1 : 0;
    if (pin == 16)
        gpio16_output_set((uint8)v);
    else
        GPIO_OUTPUT_SET(pin, v);
    return S_VOID;
}

static value prim_pin_read(value args)
{
    int pin = pin_arg(CAR(args), "pin-read");
    int v = pin == 16 ? gpio16_input_get() : (int)GPIO_INPUT_GET(pin);
    return v ? S_TRUE : S_FALSE;
}

static value prim_pin_toggle(value args)
{
    int pin = pin_arg(CAR(args), "pin-toggle");
    int v = pin == 16 ? gpio16_input_get() : (int)GPIO_INPUT_GET(pin);
    if (pin == 16)
        gpio16_output_set((uint8)!v);
    else
        GPIO_OUTPUT_SET(pin, !v);
    return S_VOID;
}

static void gpio_isr(void *arg)
{
    uint32 status = GPIO_REG_READ(GPIO_STATUS_ADDRESS) & 0xFFFF;
    GPIO_REG_WRITE(GPIO_STATUS_W1TC_ADDRESS, status);
    for (int pin = 0; pin < 16; pin++)
        if (status & (1u << pin))
            esp_event_post_isr(EV_GPIO, pin, 0);
}

void hw_gpio_dispatch(int pin, int arg2)
{
    (void)arg2;
    if (pin < 0 || pin >= 16)
        return;
    value proc = gpio_procs[pin];
    if (proc != S_FALSE)
        lisp_apply(proc, cons(FIXNUM(pin), S_NIL));
}

static value prim_pin_on_irq(value args)
{
    int pin = pin_arg(CAR(args), "pin-on-irq");
    value edge = CAR(CDR(args));
    value proc = CAR(CDR(CDR(args)));
    if (pin == 16)
        lisp_error("pin-on-irq: GPIO16 does not support interrupts");
    if (!IS_PTR(proc) || (VTYPE(proc) != T_CLOSURE && VTYPE(proc) != T_PRIMITIVE))
        lisp_error("pin-on-irq: expected a procedure");

    GPIO_INT_TYPE type;
    if (edge == sym_rising) type = GPIO_PIN_INTR_POSEDGE;
    else if (edge == sym_falling) type = GPIO_PIN_INTR_NEGEDGE;
    else if (edge == sym_any) type = GPIO_PIN_INTR_ANYEDGE;
    else if (edge == sym_low) type = GPIO_PIN_INTR_LOLEVEL;
    else if (edge == sym_high) type = GPIO_PIN_INTR_HILEVEL;
    else lisp_error("pin-on-irq: expected 'rising, 'falling, 'any, 'low or 'high");

    if (!gpio_irq_installed) {
        gpio_intr_handler_register((void *)gpio_isr, NULL);
        _xt_isr_unmask(1 << ETS_GPIO_INUM);
        gpio_irq_installed = 1;
    }
    gpio_procs[pin] = proc;
    gpio_pin_intr_state_set((uint32)pin, type);
    return S_VOID;
}

static value prim_pin_off_irq(value args)
{
    int pin = pin_arg(CAR(args), "pin-off-irq");
    if (pin == 16)
        return S_VOID;
    gpio_pin_intr_state_set((uint32)pin, GPIO_PIN_INTR_DISABLE);
    gpio_procs[pin] = S_FALSE;
    return S_VOID;
}

static const LispPrim gpio_prims[] = {
    { "pin-mode", prim_pin_mode, 2, 2 },
    { "pin-write", prim_pin_write, 2, 2 },
    { "pin-read", prim_pin_read, 1, 1 },
    { "pin-toggle", prim_pin_toggle, 1, 1 },
    { "pin-on-irq", prim_pin_on_irq, 3, 3 },
    { "pin-off-irq", prim_pin_off_irq, 1, 1 },
};

void hw_gpio_init(void)
{
    sym_input = lisp_intern("input");
    sym_output = lisp_intern("output");
    sym_pullup = lisp_intern("input-pullup");
    sym_rising = lisp_intern("rising");
    sym_falling = lisp_intern("falling");
    sym_any = lisp_intern("any");
    sym_low = lisp_intern("low");
    sym_high = lisp_intern("high");

    for (int i = 0; i < 16; i++)
        gpio_procs[i] = S_FALSE;
    lisp_gc_add_root(gpio_procs, sizeof(gpio_procs));

    esp_event_register(EV_GPIO, hw_gpio_dispatch);
    lisp_define_prims(gpio_prims, sizeof(gpio_prims) / sizeof(gpio_prims[0]));
}

#endif /* LISP_FEATURE_GPIO */
