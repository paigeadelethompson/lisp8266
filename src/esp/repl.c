/*
 * repl.c - interactive line editor and REPL over UART0.
 */
#include <string.h>

#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lisp/lisp.h"
#include "esp/esp_runtime.h"

#define LINE_MAX 128
#define ACC_MAX 768
#define HIST_LEN 4

static char history[HIST_LEN][LINE_MAX];
static int hist_count;

static void out_cstr(const char *s)
{
    while (*s)
        esp_console_putc(*s++);
}

static void hist_add(const char *line)
{
    if (!line[0])
        return;
    if (hist_count > 0 &&
        strcmp(history[(hist_count - 1) % HIST_LEN], line) == 0)
        return;
    strncpy(history[hist_count % HIST_LEN], line, LINE_MAX - 1);
    history[hist_count % HIST_LEN][LINE_MAX - 1] = 0;
    hist_count++;
}

static const char *hist_get(int i)
{
    int available = hist_count < HIST_LEN ? hist_count : HIST_LEN;
    if (i < 0 || i >= available)
        return NULL;
    return history[(hist_count - 1 - i) % HIST_LEN];
}

static void replace_line(const char *newline, char *buf, int *np)
{
    int n = *np;
    while (n-- > 0)
        out_cstr("\b \b");
    int len = (int)strlen(newline);
    memcpy(buf, newline, (size_t)len + 1);
    out_cstr(buf);
    *np = len;
}

static int read_line(char *buf, int max, const char *prompt)
{
    out_cstr(prompt);
    int n = 0;
    int hist_idx = -1;
    buf[0] = 0;

    for (;;) {
        esp_events_pump();
        int c = esp_console_getc_timeout(20);
        if (c < 0)
            continue;
        if (c == '\r' || c == '\n') {
            out_cstr("\r\n");
            break;
        }
        if (c == 3) {
            esp_break_clear();
            out_cstr("^C\r\n");
            return -1;
        }
        if (c == 4) {
            if (n == 0)
                return -2;
            continue;
        }
        if (c == 127 || c == 8) {
            if (n) {
                n--;
                out_cstr("\b \b");
            }
            continue;
        }
        if (c == 12) {
            out_cstr("\033[2J\033[H");
            out_cstr(prompt);
            out_cstr(buf);
            continue;
        }
        if (c == 27) {
            int a = esp_console_getc_timeout(5);
            int b = esp_console_getc_timeout(5);
            if (a == '[' && b == 'A') {
                const char *h = hist_get(hist_idx + 1);
                if (h) {
                    hist_idx++;
                    replace_line(h, buf, &n);
                }
            } else if (a == '[' && b == 'B') {
                if (hist_idx > 0) {
                    hist_idx--;
                    replace_line(hist_get(hist_idx), buf, &n);
                } else if (hist_idx == 0) {
                    hist_idx = -1;
                    replace_line("", buf, &n);
                }
            }
            continue;
        }
        if (c >= 32 && c < 127 && n < max - 1) {
            buf[n++] = (char)c;
            buf[n] = 0;
            esp_console_putc(c);
        }
    }
    buf[n] = 0;
    if (n > 0)
        hist_add(buf);
    return n;
}

static void print_error(value err)
{
    lisp_print_error(err, L.cur_out);
}

/*
 * Read and evaluate all datums in text.  Returns 1 when the input ended
 * inside a datum (continuation needed), 0 otherwise.
 */
static int repl_eval(const char *text, int len)
{
    esp_break_clear();
    value port = make_string_input_port(text, (size_t)len);
    value fname = make_string_cstr("<repl>");
    int incomplete = 0;

    LispHandler h;
    LispHandler *volatile prev = L.handlers;
    int volatile depth = L.eval_depth;
    value volatile winders = L.winders;

    h.prev = prev;
    h.depth = depth;
    h.winders = winders;
    L.handlers = &h;

    if (setjmp(h.jb) == 0) {
        for (;;) {
            int line = 1, col = 0;
            value form = lisp_read_located(port, &line, &col);
            if (form == S_EOF)
                break;
            if (form == S_INCOMPLETE) {
                incomplete = 1;
                break;
            }
            L.current_loc = make_location(fname, line, col + 1);
            value r = lisp_eval_global(form);
            if (r != S_VOID) {
                lisp_write(r, L.cur_out, 0);
                port_write_char(L.cur_out, '\n');
            }
        }
        L.handlers = prev;
    } else {
        L.handlers = prev;
        L.eval_depth = depth;
        L.winders = winders;
        value err = L.raised;
        L.raised = S_UNDEF;
        print_error(err);
        incomplete = 0;
    }
    return incomplete;
}

static void run_meta(char *line)
{
    char *cmd = line + 1;
    char *arg = strchr(cmd, ' ');
    if (arg) {
        *arg++ = 0;
        while (*arg == ' ')
            arg++;
    }

    char expr[300];
    if (strcmp(cmd, "help") == 0) {
        out_cstr("  ,help          this help\r\n"
                 "  ,load FILE     load a Scheme file\r\n"
                 "  ,gc            collect garbage\r\n"
                 "  ,heap          heap statistics\r\n"
                 "  ,files         list SPIFFS files\r\n"
                 "  ,reset         reboot the board\r\n");
        return;
    }
    if (strcmp(cmd, "load") == 0 && arg && strlen(arg) < 200) {
        snprintf(expr, sizeof(expr), "(load \"%s\")", arg);
    } else if (strcmp(cmd, "gc") == 0) {
        strcpy(expr, "(gc)");
    } else if (strcmp(cmd, "heap") == 0) {
        strcpy(expr, "(heap-stats)");
    } else if (strcmp(cmd, "files") == 0) {
        strcpy(expr, "(list-directory)");
    } else if (strcmp(cmd, "reset") == 0) {
        strcpy(expr, "(reset)");
    } else {
        out_cstr("unknown command, try ,help\r\n");
        return;
    }
    repl_eval(expr, (int)strlen(expr));
}

void esp_repl(void)
{
    char acc[ACC_MAX];
    int acclen = 0;
    char line[LINE_MAX];

    for (;;) {
        int n = read_line(line, sizeof(line), acclen ? "....> " : "lisp> ");
        if (n == -2)
            continue;
        if (n < 0) {
            acclen = 0;
            continue;
        }
        if (acclen == 0 && line[0] == ',') {
            run_meta(line);
            continue;
        }
        int len = (int)strlen(line);
        if (acclen + len + 1 >= ACC_MAX) {
            out_cstr("input too long\r\n");
            acclen = 0;
            continue;
        }
        memcpy(acc + acclen, line, (size_t)len);
        acclen += len;
        acc[acclen++] = '\n';
        if (repl_eval(acc, acclen) == 0)
            acclen = 0;
    }
}
