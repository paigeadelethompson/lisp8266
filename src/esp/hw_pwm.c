/*
 * hw_pwm.c - SDK software PWM (8 channels).
 */
#include "esp_common.h"
#include "pwm.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"
#include "lisp/features.h"

#if LISP_FEATURE_PWM

static int pwm_inited;
static uint32_t pwm_info[8][3];
static uint32_t pwm_duty[8];

static int pwm_pin(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected a pin number", who);
    int pin = (int)FIXNUM_VAL(v);
    if (pin < 0 || pin > 15)
        lisp_error("%s: PWM pin must be 0..15", who);
    return pin;
}

static int pwm_channel(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected a channel number", who);
    int ch = (int)FIXNUM_VAL(v);
    if (!pwm_inited || ch < 0 || ch > 7)
        lisp_error("%s: channel must be 0..7", who);
    return ch;
}

static int pwm_duty_arg(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected a duty number", who);
    int d = (int)FIXNUM_VAL(v);
    if (d < 0 || d > PWM_DEPTH)
        lisp_error("%s: duty must be 0..%d", who, PWM_DEPTH);
    return d;
}

static value prim_pwm_init(value args)
{
    if (pwm_inited)
        lisp_error("pwm-init: PWM is already initialized");
    if (!IS_FIXNUM(CAR(args)))
        lisp_error("pwm-init: expected a frequency");

    int freq = (int)FIXNUM_VAL(CAR(args));
    if (freq <= 0)
        lisp_error("pwm-init: frequency must be positive");

    int n = 0;
    for (value l = CDR(args); l != S_NIL && n < 8; l = CDR(l), n++) {
        int pin = pwm_pin(CAR(l), "pwm-init");
        uint32_t mux, func;
        esp_pin_mux(pin, &mux, &func);
        pwm_info[n][0] = mux;
        pwm_info[n][1] = func;
        pwm_info[n][2] = (uint32_t)pin;
        pwm_duty[n] = 0;
    }
    if (n == 0)
        lisp_error("pwm-init: expected at least one pin");

    pwm_init((uint32_t)(1000000 / freq), pwm_duty, (uint32_t)n, pwm_info);
    pwm_start();
    pwm_inited = 1;
    return FIXNUM(n);
}

static value prim_pwm_set(value args)
{
    int ch = pwm_channel(CAR(args), "pwm-set");
    int duty = pwm_duty_arg(CAR(CDR(args)), "pwm-set");
    pwm_set_duty((uint32_t)duty, (uint8_t)ch);
    pwm_start();
    return S_VOID;
}

static value prim_pwm_duty(value args)
{
    int ch = pwm_channel(CAR(args), "pwm-duty");
    return FIXNUM((int)pwm_get_duty((uint8_t)ch));
}

static value prim_pwm_period(value args)
{
    if (!IS_FIXNUM(CAR(args)))
        lisp_error("pwm-period: expected microseconds");
    int us = (int)FIXNUM_VAL(CAR(args));
    if (us <= 0)
        lisp_error("pwm-period: must be positive");
    pwm_set_period((uint32_t)us);
    pwm_start();
    return FIXNUM((int)pwm_get_period());
}

static value prim_pwm_stop(value args)
{
    (void)args;
    if (!pwm_inited)
        return S_VOID;
    for (int i = 0; i < 8; i++)
        pwm_set_duty(0, (uint8_t)i);
    pwm_start();
    return S_VOID;
}

static const LispPrim pwm_prims[] = {
    { "pwm-init", prim_pwm_init, 2, -1 },
    { "pwm-set", prim_pwm_set, 2, 2 },
    { "pwm-duty", prim_pwm_duty, 1, 1 },
    { "pwm-period", prim_pwm_period, 1, 1 },
    { "pwm-stop", prim_pwm_stop, 0, 0 },
};

void hw_pwm_init(void)
{
    lisp_define_prims(pwm_prims, sizeof(pwm_prims) / sizeof(pwm_prims[0]));
}

#endif /* LISP_FEATURE_PWM */
