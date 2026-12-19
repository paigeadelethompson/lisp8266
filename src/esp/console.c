/*
 * console.c - UART0 console for the REPL.
 *
 * TX/RX use the UART FIFO registers directly; the driver library is only
 * used to configure baud rate and framing.
 */
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp8266/uart_register.h"
#include "uart.h"

#include "esp_runtime.h"

void lisp_plat_init(void)
{
    /* console and filesystem are initialized explicitly from the boot task */
}

void lisp_plat_fatal(void)
{
    system_restart();
    for (;;)
        ;
}

void esp_console_init(uint32_t baud){
    UART_ConfigTypeDef cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.baud_rate = (UART_BautRate)baud;
    cfg.data_bits = UART_WordLength_8b;
    cfg.parity = USART_Parity_None;
    cfg.stop_bits = USART_StopBits_1;
    cfg.flow_ctrl = USART_HardwareFlowControl_None;
    cfg.UART_RxFlowThresh = 120;
    cfg.UART_InverseMask = UART_None_Inverse;
    UART_ParamConfig(UART0, &cfg);
    UART_SetPrintPort(UART0);
}

static int rx_available(void)
{
    return (int)((READ_PERI_REG(UART_STATUS(UART0)) >> UART_RXFIFO_CNT_S) &
                 UART_RXFIFO_CNT);
}

int esp_console_getc(void)
{
    if (!rx_available())
        return -1;
    return (int)(READ_PERI_REG(UART_FIFO(UART0)) & 0xFF);
}

void esp_console_putc(int c)
{
    while (((READ_PERI_REG(UART_STATUS(UART0)) >> UART_TXFIFO_CNT_S) &
            UART_TXFIFO_CNT) >= 126)
        ;
    WRITE_PERI_REG(UART_FIFO(UART0), (uint32_t)c & 0xFF);
}

void esp_console_printf(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if (n > (int)sizeof(buf) - 1)
        n = (int)sizeof(buf) - 1;
    lisp_plat_console_write(buf, n);
}

int esp_console_getc_timeout(int ms)
{
    int waited = 0;
    for (;;) {
        int c = esp_console_getc();
        if (c >= 0)
            return c;
        if (ms >= 0 && waited >= ms)
            return -1;
        vTaskDelay(1);
        waited += 1000 / configTICK_RATE_HZ;
    }
}

int esp_console_getc_blocking(void)
{
    for (;;) {
        int c = esp_console_getc();
        if (c >= 0)
            return c;
        vTaskDelay(1);
    }
}

int lisp_plat_console_read(void *buf, int len)
{
    if (len <= 0)
        return 0;
    int c = esp_console_getc_blocking();
    int n = 0;
    ((uint8_t *)buf)[n++] = (uint8_t)c;
    while (n < len) {
        int d = esp_console_getc();
        if (d < 0)
            break;
        ((uint8_t *)buf)[n++] = (uint8_t)d;
    }
    return n;
}

int lisp_plat_console_write(const void *buf, int len)
{
    const uint8_t *p = (const uint8_t *)buf;
    for (int i = 0; i < len; i++)
        esp_console_putc(p[i]);
    return len;
}

int lisp_plat_console_pending(void)
{
    return rx_available();
}
