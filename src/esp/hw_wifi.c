/*
 * hw_wifi.c - lazy Wi-Fi initialization and Wi-Fi primitives.
 */
#include <string.h>

#include "esp_common.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"
#include "lisp/features.h"

#if LISP_FEATURE_WIFI

static int wifi_ready;
static value wifi_event_proc = S_FALSE;

static void wifi_event_cb(System_Event_t *evt)
{
    if (evt)
        esp_event_post(EV_WIFI, (int)evt->event_id, 0);
}

/* Called once at boot: keep the radio idle until Scheme asks for it. */
void hw_wifi_boot(void)
{
    wifi_station_set_auto_connect(false);
}

static void wifi_ensure(void)
{
    if (wifi_ready)
        return;
    wifi_set_event_handler_cb(wifi_event_cb);
    wifi_ready = 1;
}

static void ip_to_buf(struct ip_addr *ip, char *buf, size_t n)
{
    uint32_t a = ip->addr;
    snprintf(buf, n, "%u.%u.%u.%u", (unsigned)(a & 0xFF),
             (unsigned)((a >> 8) & 0xFF), (unsigned)((a >> 16) & 0xFF),
             (unsigned)((a >> 24) & 0xFF));
}

static value ip_value(int if_index)
{
    struct ip_info info;
    char buf[20];
    if (!wifi_get_ip_info((WIFI_INTERFACE)if_index, &info))
        return S_FALSE;
    if (info.ip.addr == 0)
        return S_FALSE;
    ip_to_buf(&info.ip, buf, sizeof(buf));
    return make_string_cstr(buf);
}

static void copy_string_arg(value v, char *dst, size_t max, const char *who)
{
    if (!IS_PTR(v) || VTYPE(v) != T_STRING)
        lisp_error("%s: expected a string", who);
    size_t len = STR_LEN(v);
    if (len > max)
        lisp_error("%s: string too long", who);
    memcpy(dst, STR_BYTES(v), len);
}

static value station_status_symbol(void)
{
    const char *name = "unknown";
    switch (wifi_station_get_connect_status()) {
    case STATION_IDLE: name = "idle"; break;
    case STATION_CONNECTING: name = "connecting"; break;
    case STATION_WRONG_PASSWORD: name = "wrong-password"; break;
    case STATION_NO_AP_FOUND: name = "no-ap"; break;
    case STATION_CONNECT_FAIL: name = "connect-failed"; break;
    case STATION_GOT_IP: name = "got-ip"; break;
    default: break;
    }
    return lisp_intern(name);
}

static value prim_wifi_mode(value args)
{
    value m = CAR(args);
    WIFI_MODE mode = NULL_MODE;
    if (m == lisp_intern("station")) mode = STATION_MODE;
    else if (m == lisp_intern("ap")) mode = SOFTAP_MODE;
    else if (m == lisp_intern("ap+station")) mode = STATIONAP_MODE;
    else if (m == lisp_intern("off")) mode = NULL_MODE;
    else lisp_error("wifi-mode: expected 'station, 'ap, 'ap+station or 'off");
    wifi_ensure();
    wifi_set_opmode_current(mode);
    return lisp_intern(wifi_get_opmode() == STATION_MODE ? "station" :
                       wifi_get_opmode() == SOFTAP_MODE ? "ap" :
                       wifi_get_opmode() == STATIONAP_MODE ? "ap+station" : "off");
}

static value prim_wifi_connect(value args)
{
    char ssid[33] = {0}, pass[65] = {0};
    copy_string_arg(CAR(args), ssid, 32, "wifi-connect");
    if (CDR(args) != S_NIL)
        copy_string_arg(CAR(CDR(args)), pass, 64, "wifi-connect");
    int timeout = 15000;
    if (CDR(CDR(args)) != S_NIL && IS_FIXNUM(CAR(CDR(CDR(args)))))
        timeout = (int)FIXNUM_VAL(CAR(CDR(CDR(args))));

    wifi_ensure();
    if (wifi_get_opmode() == NULL_MODE)
        wifi_set_opmode_current(STATION_MODE);

    struct station_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    memcpy(cfg.ssid, ssid, strlen(ssid));
    memcpy(cfg.password, pass, strlen(pass));
    wifi_station_set_config(&cfg);
    wifi_station_connect();

    for (int waited = 0; waited < timeout; waited += 100) {
        STATION_STATUS st = wifi_station_get_connect_status();
        if (st == STATION_GOT_IP)
            return ip_value(0);
        if (st == STATION_WRONG_PASSWORD || st == STATION_NO_AP_FOUND ||
            st == STATION_CONNECT_FAIL)
            return S_FALSE;
        vTaskDelay(10);
    }
    return S_FALSE;
}

static value prim_wifi_disconnect(value args)
{
    (void)args;
    wifi_ensure();
    wifi_station_disconnect();
    return S_VOID;
}

static value prim_wifi_status(value args)
{
    (void)args;
    return station_status_symbol();
}

static value prim_wifi_ip(value args)
{
    (void)args;
    return ip_value(0);
}

static value prim_wifi_ap_ip(value args)
{
    (void)args;
    return ip_value(1);
}

static value prim_wifi_rssi(value args)
{
    (void)args;
    return make_integer((int64_t)wifi_station_get_rssi());
}

#define SCAN_MAX 20
static volatile int scan_done;
static int scan_count;
static struct {
    char ssid[33];
    int rssi;
    int channel;
} scan_results[SCAN_MAX];

static void scan_cb(void *arg, STATUS status)
{
    scan_count = 0;
    if (status == OK && arg) {
        struct bss_info *b = (struct bss_info *)arg;
        while (b && scan_count < SCAN_MAX) {
            int n = b->ssid_len;
            if (n > 32)
                n = 32;
            memcpy(scan_results[scan_count].ssid, b->ssid, (size_t)n);
            scan_results[scan_count].ssid[n] = 0;
            scan_results[scan_count].rssi = b->rssi;
            scan_results[scan_count].channel = b->channel;
            scan_count++;
            b = STAILQ_NEXT(b, next);
        }
    }
    scan_done = 1;
}

static value prim_wifi_scan(value args)
{
    (void)args;
    wifi_ensure();
    if (wifi_get_opmode() == NULL_MODE)
        wifi_set_opmode_current(STATION_MODE);

    scan_done = 0;
    scan_count = 0;
    if (!wifi_station_scan(NULL, scan_cb))
        return S_FALSE;

    for (int i = 0; i < 1000 && !scan_done; i++)
        vTaskDelay(10);
    if (!scan_done)
        return S_FALSE;

    value head = S_NIL, tail = S_NIL;
    for (int i = 0; i < scan_count; i++) {
        value entry = cons(make_string_cstr(scan_results[i].ssid),
                           cons(FIXNUM(scan_results[i].rssi),
                                cons(FIXNUM(scan_results[i].channel), S_NIL)));
        value cell = cons(entry, S_NIL);
        if (tail == S_NIL) head = cell; else SET_CDR(tail, cell);
        tail = cell;
    }
    return head;
}

static value prim_wifi_ap_start(value args)
{
    char ssid[33] = {0}, pass[65] = {0};
    copy_string_arg(CAR(args), ssid, 32, "wifi-ap-start");
    if (CDR(args) != S_NIL)
        copy_string_arg(CAR(CDR(args)), pass, 64, "wifi-ap-start");

    wifi_ensure();
    WIFI_MODE mode = wifi_get_opmode();
    if (mode == STATION_MODE || mode == STATIONAP_MODE)
        wifi_set_opmode_current(STATIONAP_MODE);
    else
        wifi_set_opmode_current(SOFTAP_MODE);

    struct softap_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    memcpy(cfg.ssid, ssid, strlen(ssid));
    cfg.ssid_len = (uint8)strlen(ssid);
    memcpy(cfg.password, pass, strlen(pass));
    cfg.channel = 6;
    cfg.authmode = strlen(pass) ? AUTH_WPA2_PSK : AUTH_OPEN;
    cfg.ssid_hidden = 0;
    cfg.max_connection = 4;
    cfg.beacon_interval = 100;
    wifi_softap_set_config(&cfg);
    wifi_softap_dhcps_start();
    return ip_value(1);
}

static value prim_wifi_hostname(value args)
{
    static char hostname[64];
    copy_string_arg(CAR(args), hostname, sizeof(hostname) - 1, "wifi-hostname");
    hostname[STR_LEN(CAR(args))] = 0;
    wifi_station_set_hostname(hostname);
    return S_VOID;
}

static value prim_wifi_mac(value args)
{
    (void)args;
    uint8 mac[6];
    char buf[20];
    if (!wifi_get_macaddr((WIFI_INTERFACE)0, mac))
        return S_FALSE;
    snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return make_string_cstr(buf);
}

static value prim_wifi_on_event(value args)
{
    wifi_event_proc = CAR(args);
    return S_VOID;
}

static value prim_wifi_off_event(value args)
{
    (void)args;
    wifi_event_proc = S_FALSE;
    return S_VOID;
}

void hw_wifi_dispatch(int event, int arg2)
{
    (void)arg2;
    if (wifi_event_proc != S_FALSE)
        lisp_apply(wifi_event_proc, cons(FIXNUM(event), S_NIL));
}

static const LispPrim wifi_prims[] = {
    { "wifi-mode", prim_wifi_mode, 1, 1 },
    { "wifi-connect", prim_wifi_connect, 1, 3 },
    { "wifi-disconnect", prim_wifi_disconnect, 0, 0 },
    { "wifi-status", prim_wifi_status, 0, 0 },
    { "wifi-ip", prim_wifi_ip, 0, 0 },
    { "wifi-ap-ip", prim_wifi_ap_ip, 0, 0 },
    { "wifi-rssi", prim_wifi_rssi, 0, 0 },
    { "wifi-scan", prim_wifi_scan, 0, 0 },
    { "wifi-ap-start", prim_wifi_ap_start, 1, 2 },
    { "wifi-hostname", prim_wifi_hostname, 1, 1 },
    { "wifi-mac", prim_wifi_mac, 0, 0 },
    { "wifi-on-event", prim_wifi_on_event, 1, 1 },
    { "wifi-off-event", prim_wifi_off_event, 0, 0 },
};

void hw_wifi_init(void)
{
    lisp_gc_add_root(&wifi_event_proc, sizeof(wifi_event_proc));
    esp_event_register(EV_WIFI, hw_wifi_dispatch);
    lisp_define_prims(wifi_prims, sizeof(wifi_prims) / sizeof(wifi_prims[0]));
}

#endif /* LISP_FEATURE_WIFI */
