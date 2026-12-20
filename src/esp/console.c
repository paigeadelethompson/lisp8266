/*
 * console.c - UART0 console for the REPL.
 *
 * RX is interrupt driven into a ring buffer; TX writes the UART FIFO
 * directly.  The driver library is only used to configure baud rate and
 * framing.
 */
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp8266/uart_register.h"
#include "uart.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"

#define RX_RING_SIZE 256

static volatile uint8_t rx_ring[RX_RING_SIZE];
static volatile uint16_t rx_head;
static volatile uint16_t rx_tail;
static volatile int break_requested;

void lisp_plat_init(void)
{
}

void lisp_plat_fatal(void)
{
    system_restart();
    for (;;)
        ;
}

void lisp_plat_exit(int code)
{
    (void)code;
    system_restart();
    for (;;)
        ;
}

static int rx_count(void)
{
    return (int)((uint16_t)(rx_head - rx_tail) % RX_RING_SIZE);
}

static void rx_push(uint8_t c)
{
    uint16_t next = (uint16_t)((rx_head + 1) % RX_RING_SIZE);
    if (next == rx_tail)
        return; /* full: drop */
    rx_ring[rx_head] = c;
    rx_head = next;
}

static void uart_isr(void *arg)
{
    (void)arg;
    uint32_t st = READ_PERI_REG(UART_INT_ST(UART0));
    while (st) {
        if (st & (UART_RXFIFO_FULL_INT_ST | UART_RXFIFO_TOUT_INT_ST)) {
            while (((READ_PERI_REG(UART_STATUS(UART0)) >> UART_RXFIFO_CNT_S) &
                    UART_RXFIFO_CNT)) {
                uint8_t c = (uint8_t)(READ_PERI_REG(UART_FIFO(UART0)) & 0xFF);
                if (c == 3)
                    break_requested = 1;
                rx_push(c);
            }
            WRITE_PERI_REG(UART_INT_CLR(UART0),
                           UART_RXFIFO_FULL_INT_CLR | UART_RXFIFO_TOUT_INT_CLR);
        } else if (st & UART_FRM_ERR_INT_ST) {
            WRITE_PERI_REG(UART_INT_CLR(UART0), UART_FRM_ERR_INT_CLR);
        } else {
            WRITE_PERI_REG(UART_INT_CLR(UART0), st);
        }
        st = READ_PERI_REG(UART_INT_ST(UART0));
    }
}

void esp_console_init(uint32_t baud)
{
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

    rx_head = rx_tail = 0;
    break_requested = 0;
    while (((READ_PERI_REG(UART_STATUS(UART0)) >> UART_RXFIFO_CNT_S) &
            UART_RXFIFO_CNT))
        (void)(READ_PERI_REG(UART_FIFO(UART0)) & 0xFF);

    UART_IntrConfTypeDef ic;
    ic.UART_IntrEnMask = UART_RXFIFO_FULL_INT_ENA | UART_RXFIFO_TOUT_INT_ENA |
                         UART_FRM_ERR_INT_ENA;
    ic.UART_RX_FifoFullIntrThresh = 64;
    ic.UART_RX_TimeOutIntrThresh = 2;
    ic.UART_TX_FifoEmptyIntrThresh = 20;
    UART_IntrConfig(UART0, &ic);
    UART_intr_handler_register((void *)uart_isr, NULL);
    ETS_UART_INTR_ENABLE();
}

int esp_console_getc(void)
{
    if (rx_head == rx_tail)
        return -1;
    int c = rx_ring[rx_tail];
    rx_tail = (uint16_t)((rx_tail + 1) % RX_RING_SIZE);
    return c;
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
        if (esp_tasks_active() > 1)
            esp_tasks_yield();
    }
}

int esp_console_getc_blocking(void)
{
    for (;;) {
        int c = esp_console_getc();
        if (c >= 0)
            return c;
        vTaskDelay(1);
        if (esp_tasks_active() > 1)
            esp_tasks_yield();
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
    return rx_count();
}

int lisp_plat_break_requested(void)
{
    int v = break_requested;
    break_requested = 0;
    return v;
}

void esp_break_clear(void)
{
    break_requested = 0;
}

void lisp_plat_idle(void)
{
    esp_events_pump();
    system_soft_wdt_feed();
    if (esp_tasks_active() > 1)
        esp_tasks_yield();
}
