/*
 * hw_net.c - TCP/UDP sockets and DNS over lwIP.
 */
#include <string.h>

#include "esp_common.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"
#include "lisp/features.h"

#if LISP_FEATURE_NET

static int sock_arg(value v, const char *who)
{
    if (!IS_FIXNUM(v))
        lisp_error("%s: expected a socket", who);
    int fd = (int)FIXNUM_VAL(v);
    if (fd < 0)
        lisp_error("%s: invalid socket", who);
    return fd;
}

static int int_arg(value v, int min, int max, const char *who)
{
    int64_t n = 0;
    if (IS_FIXNUM(v))
        n = FIXNUM_VAL(v);
    else if (IS_PTR(v) && VTYPE(v) == T_INTEGER)
        n = INT_VAL(v);
    else
        lisp_error("%s: expected an integer", who);
    if (n < min || n > max)
        lisp_error("%s: value out of range", who);
    return (int)n;
}

static void str_arg(value v, char *buf, size_t n, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_STRING)
        lisp_error("%s: expected a string", who);
    size_t len = STR_LEN(v);
    if (len >= n)
        lisp_error("%s: string too long", who);
    memcpy(buf, STR_BYTES(v), len);
    buf[len] = 0;
}

static void ip_to_buf(struct in_addr *a, char *buf, size_t n)
{
    uint32_t v = a->s_addr;
    snprintf(buf, n, "%u.%u.%u.%u", (unsigned)(v & 0xFF),
             (unsigned)((v >> 8) & 0xFF), (unsigned)((v >> 16) & 0xFF),
             (unsigned)((v >> 24) & 0xFF));
}

static value ip_string(struct in_addr *a)
{
    char buf[20];
    ip_to_buf(a, buf, sizeof(buf));
    return make_string_cstr(buf);
}

static int resolve(const char *host, struct sockaddr_in *addr, int port)
{
    struct hostent *he = gethostbyname(host);
    if (!he)
        return -1;
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_port = htons((uint16_t)port);
    memcpy(&addr->sin_addr, he->h_addr, (size_t)he->h_length);
    return 0;
}

static value prim_tcp_connect(value args)
{
    char host[128];
    str_arg(CAR(args), host, sizeof(host), "tcp-connect");
    int port = int_arg(CAR(CDR(args)), 1, 65535, "tcp-connect");

    struct sockaddr_in addr;
    if (resolve(host, &addr, port) != 0)
        return S_FALSE;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return S_FALSE;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return S_FALSE;
    }
    return FIXNUM(fd);
}

static value prim_tcp_listen(value args)
{
    int port = int_arg(CAR(args), 1, 65535, "tcp-listen");
    int backlog = CDR(args) != S_NIL
        ? int_arg(CAR(CDR(args)), 1, 16, "tcp-listen") : 4;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return S_FALSE;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(fd, backlog) != 0) {
        close(fd);
        return S_FALSE;
    }
    return FIXNUM(fd);
}

static value prim_tcp_accept(value args)
{
    int fd = sock_arg(CAR(args), "tcp-accept");
    struct sockaddr_in peer;
    socklen_t len = sizeof(peer);
    int c = accept(fd, (struct sockaddr *)&peer, &len);
    if (c < 0)
        return S_FALSE;
    return FIXNUM(c);
}

static value prim_socket_read(value args)
{
    int fd = sock_arg(CAR(args), "socket-read");
    int max = CDR(args) != S_NIL
        ? int_arg(CAR(CDR(args)), 1, 256, "socket-read") : 128;
    if (CDR(CDR(args)) != S_NIL) {
        int ms = int_arg(CAR(CDR(CDR(args))), 0, 600000, "socket-read");
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }
    char buf[256];
    int n = recv(fd, buf, (size_t)max, 0);
    if (n == 0)
        return S_EOF;
    if (n < 0)
        return S_FALSE;
    return make_string(buf, (size_t)n);
}

static value prim_socket_write(value args)
{
    int fd = sock_arg(CAR(args), "socket-write");
    value s = CAR(CDR(args));
    if (!IS_PTR(s) || VTYPE(s) != T_STRING)
        lisp_error("socket-write: expected a string");
    int total = 0;
    int len = (int)STR_LEN(s);
    while (total < len) {
        int n = send(fd, STR_BYTES(s) + total, (size_t)(len - total), 0);
        if (n <= 0)
            break;
        total += n;
    }
    return FIXNUM(total);
}

static value prim_socket_close(value args)
{
    int fd = sock_arg(CAR(args), "socket-close");
    close(fd);
    return S_VOID;
}

static value prim_udp_open(value args)
{
    (void)args;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    return fd < 0 ? S_FALSE : FIXNUM(fd);
}

static value prim_udp_send(value args)
{
    int fd = sock_arg(CAR(args), "udp-send");
    char host[128];
    char ipbuf[20] = "0.0.0.0";
    str_arg(CAR(CDR(args)), host, sizeof(host), "udp-send");
    int port = int_arg(CAR(CDR(CDR(args))), 1, 65535, "udp-send");
    value s = CAR(CDR(CDR(CDR(args))));
    if (!IS_PTR(s) || VTYPE(s) != T_STRING)
        lisp_error("udp-send: expected a string");

    struct sockaddr_in addr;
    if (resolve(host, &addr, port) != 0) {
        if (inet_aton(host, &addr.sin_addr) == 0)
            return S_FALSE;
        addr.sin_family = AF_INET;
        addr.sin_port = htons((uint16_t)port);
    }
    (void)ipbuf;
    int n = sendto(fd, STR_BYTES(s), STR_LEN(s), 0,
                   (struct sockaddr *)&addr, sizeof(addr));
    return FIXNUM(n);
}

static value prim_udp_recv(value args)
{
    int fd = sock_arg(CAR(args), "udp-recv");
    int max = CDR(args) != S_NIL
        ? int_arg(CAR(CDR(args)), 1, 256, "udp-recv") : 128;
    if (CDR(CDR(args)) != S_NIL) {
        int ms = int_arg(CAR(CDR(CDR(args))), 0, 600000, "udp-recv");
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }
    char buf[256];
    struct sockaddr_in from;
    socklen_t flen = sizeof(from);
    int n = recvfrom(fd, buf, (size_t)max, 0, (struct sockaddr *)&from, &flen);
    if (n <= 0)
        return S_FALSE;
    value str = make_string(buf, (size_t)n);
    value ip = ip_string(&from.sin_addr);
    value port = FIXNUM(ntohs(from.sin_port));
    return cons(str, cons(ip, cons(port, S_NIL)));
}

static value prim_dns_resolve(value args)
{
    char host[128];
    str_arg(CAR(args), host, sizeof(host), "dns-resolve");
    struct hostent *he = gethostbyname(host);
    if (!he)
        return S_FALSE;
    struct in_addr a;
    memcpy(&a, he->h_addr, 4);
    return ip_string(&a);
}

static const LispPrim net_prims[] = {
    { "tcp-connect", prim_tcp_connect, 2, 2 },
    { "tcp-listen", prim_tcp_listen, 1, 2 },
    { "tcp-accept", prim_tcp_accept, 1, 1 },
    { "socket-read", prim_socket_read, 1, 3 },
    { "socket-write", prim_socket_write, 2, 2 },
    { "socket-close", prim_socket_close, 1, 1 },
    { "udp-open", prim_udp_open, 0, 0 },
    { "udp-send", prim_udp_send, 4, 4 },
    { "udp-recv", prim_udp_recv, 1, 3 },
    { "dns-resolve", prim_dns_resolve, 1, 1 },
};

void hw_net_init(void)
{
    lisp_define_prims(net_prims, sizeof(net_prims) / sizeof(net_prims[0]));
}

#endif /* LISP_FEATURE_NET */
