/*
 * hw_adc.c - the single 10-bit ADC input (TOUT / A0).
 */
#include "esp_common.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"
#include "lisp/features.h"

#if LISP_FEATURE_ADC

static value prim_adc_read(value args)
{
    (void)args;
    return FIXNUM(system_adc_read());
}

static value prim_adc_mv(value args)
{
    (void)args;
    /* 10-bit ADC, 0..1.0 V at the pin; NodeMCU boards divide 0..3.3 V. */
    uint32 raw = system_adc_read();
    return make_integer((int64_t)((raw * 3300U) / 1023U));
}

static const LispPrim adc_prims[] = {
    { "adc-read", prim_adc_read, 0, 0 },
    { "adc-mv", prim_adc_mv, 0, 0 },
};

void hw_adc_init(void)
{
    lisp_define_prims(adc_prims, sizeof(adc_prims) / sizeof(adc_prims[0]));
}

#endif /* LISP_FEATURE_ADC */
