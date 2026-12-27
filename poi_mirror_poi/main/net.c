/*
 * Network layer for the Wi-Fi poi.
 *
 *   - Wi-Fi station using credentials compiled in below (optionally) or saved
 *     in NVS, with a setup access point ("PoiSetup-XXXX") when there are none
 *     or the join fails.
 *   - HTTP control page + small REST API on port 80.
 *   - WebSocket /ws for low-latency live pixels and one-line commands.
 *   - UDP broadcast receiver on port 5005 ("POI1" frames from streamer apps).
 *
 * The access point password is fixed so the controls on the embedded page can
 * be reached without any app; change AP_PASS below to suit your taste.
 */

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "net.h"
#include "palettes.h"
#include "poi.h"

static const char *TAG = "poi_net";

#define WIFI_NS         "wifi"
#define AP_PASS         "poipoi1234"
#define AP_CHANNEL      1
#define AP_MAX_STA      4

/* ------------------------------------------------------------------ */
/* Wi-Fi credentials                                                   */
/* ------------------------------------------------------------------ */
/* Put your network here to hard-code it into the firmware. Leave either
 * value empty ("") to use the setup access point instead. Credentials
 * saved from the control page or /api/wifi (NVS) take priority when they
 * are present, so you can still change networks without reflashing.
 *
 * The repository default is the placeholder below — do NOT commit real
 * credentials. For a private build, override without editing the source:
 *   idf.py build -DPOI_WIFI_SSID=\"YourNetwork\" -DPOI_WIFI_PASS=\"YourPass\"
 * (see the passthrough in the top-level CMakeLists.txt). */
#ifndef POI_WIFI_SSID
#define POI_WIFI_SSID       "wifi-network-name"
#endif
#ifndef POI_WIFI_PASS
#define POI_WIFI_PASS       "wifi-password"
#endif

/* 1: fall back to the "PoiSetup-XXXX" access point when no credentials are
 *    compiled in / saved, or when the join fails.
 * 0: setup methods are off; the poi stays in station mode and keeps retrying
 *    the compiled-in network. Use this for a poi that should never broadcast
 *    its own access point. */
#ifndef POI_WIFI_SETUP_AP
#define POI_WIFI_SETUP_AP   1
#endif

/* Discovery beacon token (secure HTTPS beacon). Empty = beacon disabled;
 * set it for private builds so strangers cannot inject fake entries:
 *   idf.py build -DPOI_DISCOVER_TOKEN=\"...\"
 * The repository default stays empty — never commit a real token. */
#ifndef POI_DISCOVER_TOKEN
#define POI_DISCOVER_TOKEN   ""
#endif

/* Optional Wi-Fi autoconfig: 1 = start the setup AP immediately on first
 * boot (nothing saved in NVS yet), before trying the compiled-in network,
 * so a new owner can connect to PoiSetup-XXXX and enter their Wi-Fi on the
 * control page right away. Once a network has been saved, normal boot
 * behaviour resumes (saved network first, setup AP only as fallback).
 * Default 0: the hard-coded Wi-Fi stays the default behaviour. */
#ifndef POI_WIFI_AP_FIRST
#define POI_WIFI_AP_FIRST   0
#endif

/* Embedded control page (EMBED_FILES "www/index.html"). */
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[]   asm("_binary_index_html_end");

#if POI_BEACON
/* EMBED_TXTFILES("ca_isrg_root_x1.pem") — TLS trust anchor for the
 * discovery beacon (Let's Encrypt chain). */
extern const uint8_t ca_isrg_root_x1_pem[];
#endif

static esp_netif_t *s_netif_sta;
static esp_netif_t *s_netif_ap;
static httpd_handle_t s_httpd;

static volatile bool s_ap_mode;
static volatile bool s_connected;
static volatile bool s_suspended;
static char s_ip[16] = "0.0.0.0";
static char s_name[24] = "Poi";
static char s_ap_ssid[33] = "PoiSetup";
static char s_ssid[33];
static char s_pass[65];
static bool s_creds_saved;         /* NVS credentials won over the compiled-in ones */
static uint32_t s_restart_at;
static char s_mac_str[18];         /* lowercase hex, for the discovery beacon */
static uint32_t s_beacon_last;
static bool s_beacon_ok;

static volatile int s_udp_sock = -1;
static bool s_udp_live;
static uint32_t s_udp_last;
static bool s_ws_live;
static uint32_t s_ws_seq;

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static inline int clamp_i(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    strncpy(dst, src ? src : "", cap - 1);
    dst[cap - 1] = 0;
}

static void json_escape(char *dst, size_t cap, const char *src)
{
    size_t o = 0;
    if (!cap) return;
    for (const unsigned char *p = (const unsigned char *)src; *p && o + 2 < cap; p++) {
        if (*p == '"' || *p == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)*p;
        } else if (*p < 0x20) {
            dst[o++] = ' ';
        } else {
            dst[o++] = (char)*p;
        }
    }
    dst[o] = 0;
}

static void url_decode(char *s)
{
    char *o = s;
    while (*s) {
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char hex[3] = { s[1], s[2], 0 };
            *o++ = (char)strtol(hex, NULL, 16);
            s += 3;
        } else if (*s == '+') {
            *o++ = ' ';
            s++;
        } else {
            *o++ = *s++;
        }
    }
    *o = 0;
}

static void addf(char *b, size_t cap, size_t *off, const char *fmt, ...)
{
    if (*off >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b + *off, cap - *off, fmt, ap);
    va_end(ap);
    if (n > 0) {
        *off += (size_t)n;
        if (*off >= cap) *off = cap - 1;
    }
}

static esp_err_t reply_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t reply_ok(httpd_req_t *req)
{
    return reply_json(req, "{\"ok\":1}");
}

static esp_err_t reply_error(httpd_req_t *req, const char *msg)
{
    char b[160];
    char esc[96];
    json_escape(esc, sizeof esc, msg);
    snprintf(b, sizeof b, "{\"ok\":0,\"error\":\"%s\"}", esc);
    httpd_resp_set_status(req, "400 Bad Request");
    return reply_json(req, b);
}

/* Query string helpers. */

static bool query_get(httpd_req_t *req, char *buf, size_t cap)
{
    esp_err_t err = httpd_req_get_url_query_str(req, buf, cap);
    if (err == ESP_OK) return true;
    buf[0] = 0;
    return false;
}

static bool query_str(const char *q, const char *key, char *out, size_t cap)
{
    return q[0] && httpd_query_key_value(q, key, out, cap) == ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Wi-Fi credentials                                                   */
/* ------------------------------------------------------------------ */

static void wifi_credentials_load(void)
{
    /* start from the compiled-in network, then let saved credentials win */
    copy_str(s_ssid, sizeof s_ssid, POI_WIFI_SSID);
    copy_str(s_pass, sizeof s_pass, POI_WIFI_PASS);

    nvs_handle_t h;
    if (nvs_open(WIFI_NS, NVS_READONLY, &h) != ESP_OK) return;
    char ssid[33] = { 0 }, pass[65] = { 0 };
    size_t n = sizeof ssid;
    if (nvs_get_str(h, "ssid", ssid, &n) == ESP_OK && ssid[0]) {
        size_t p = sizeof pass;
        if (nvs_get_str(h, "pass", pass, &p) != ESP_OK) pass[0] = 0;
        copy_str(s_ssid, sizeof s_ssid, ssid);
        copy_str(s_pass, sizeof s_pass, pass);
        s_creds_saved = true;
    }
    nvs_close(h);
}

static void wifi_credentials_save(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(WIFI_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs open for wifi save failed: %s", esp_err_to_name(err));
        return;
    }
    nvs_set_str(h, "ssid", ssid);
    nvs_set_str(h, "pass", pass);
    nvs_commit(h);
    nvs_close(h);
}

static void ns_erase(const char *ns)
{
    nvs_handle_t h;
    if (nvs_open(ns, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* ------------------------------------------------------------------ */
/* IP / info                                                           */
/* ------------------------------------------------------------------ */

const char *net_ip(void)    { return s_ip; }
const char *net_name(void)  { return s_name; }
const char *net_ssid(void)  { return s_ssid; }
bool net_is_ap(void)        { return s_ap_mode; }

static void ip_from_netif(esp_netif_t *netif)
{
    if (!netif) return;
    esp_netif_ip_info_t info;
    if (esp_netif_get_ip_info(netif, &info) == ESP_OK)
        esp_ip4addr_ntoa(&info.ip, s_ip, sizeof s_ip);
}

/* ------------------------------------------------------------------ */
/* Wi-Fi events and manager                                            */
/* ------------------------------------------------------------------ */

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START:
            if (!s_ap_mode && !s_suspended && s_ssid[0]) esp_wifi_connect();
            break;
        case WIFI_EVENT_STA_DISCONNECTED:
            s_connected = false;
            if (!s_ap_mode && !s_suspended && s_ssid[0]) esp_wifi_connect();
            break;
        case WIFI_EVENT_AP_START:
            s_ap_mode = true;
            ip_from_netif(s_netif_ap);
            break;
        case WIFI_EVENT_AP_STACONNECTED: {
            const wifi_event_ap_staconnected_t *e = (const wifi_event_ap_staconnected_t *)data;
            ESP_LOGI(TAG, "client joined setup AP: " MACSTR,
                     MAC2STR(e->mac));
            break;
        }
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        esp_ip4addr_ntoa(&e->ip_info.ip, s_ip, sizeof s_ip);
        s_connected = true;
        s_ap_mode = false;
        s_beacon_last = 0;          /* announce the new lease immediately */
        ESP_LOGI(TAG, "connected to \"%s\", http://%s/", s_ssid, s_ip);
    }
}

static void start_ap(void)
{
    wifi_config_t wc = { 0 };
    copy_str((char *)wc.ap.ssid, sizeof wc.ap.ssid, s_ap_ssid);
    wc.ap.ssid_len = (uint8_t)strlen((char *)wc.ap.ssid);
    copy_str((char *)wc.ap.password, sizeof wc.ap.password, AP_PASS);
    wc.ap.channel = AP_CHANNEL;
    wc.ap.max_connection = AP_MAX_STA;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
    wc.ap.pmf_cfg.required = false;

    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &wc);
    s_ap_mode = true;               /* before start: STA_START must not connect */
    esp_wifi_start();
    ip_from_netif(s_netif_ap);

    ESP_LOGI(TAG, "setup AP \"%s\" (password %s), open http://%s/",
             s_ap_ssid, AP_PASS, s_ip);
}

/* ------------------------------------------------------------------ */
/* Discovery beacon (POI_BEACON)                                       */
/* ------------------------------------------------------------------ */
/* While the poi is connected to a Wi-Fi network it announces itself to
 * the discovery server over HTTPS (TLS, no cleartext on the wire):
 *
 *     POST https://5ch4um1.es/api/poi-discover
 *     {"name": ..., "mac": ..., "ip": ..., "token": POI_DISCOVER_TOKEN}
 *
 * The server writes one file per network, keyed by a hash of the
 * request's public source IP (taken from X-Real-IP), so a poi only ever
 * shows up in the scan lists of devices behind the same router — strangers
 * cannot enumerate them. The hosted control app's "Scan" button reads
 * those files. The beacon starts with every new DHCP lease and retries
 * quickly (15 s) until it succeeds, then settles at 60 s. Without a
 * POI_DISCOVER_TOKEN the beacon stays disabled (no unauthenticated
 * announcements). POI_BEACON=0 disables the feature entirely. */
#if POI_BEACON
#define BEACON_URL        "https://5ch4um1.es/api/poi-discover"
#define BEACON_IV_OK_S    60
#define BEACON_IV_RETRY_S 15

/* Escape " and \ for the JSON string body (names come from the control
 * page and may contain them). */
static size_t json_escape_copy(char *dst, size_t dsz, const char *src)
{
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 2 < dsz; i++) {
        if (src[i] == '"' || src[i] == '\\') dst[o++] = '\\';
        dst[o++] = src[i];
    }
    dst[o] = '\0';
    return o;
}

static bool beacon_send(void)
{
    if (!POI_DISCOVER_TOKEN[0]) {
        static bool warned;
        if (!warned) {
            warned = true;
            ESP_LOGW(TAG, "discovery beacon disabled: POI_DISCOVER_TOKEN not set");
        }
        return true;
    }

    char name[24];
    json_escape_copy(name, sizeof name, s_name);

    char body[320];
    int n = snprintf(body, sizeof body,
                     "{\"name\":\"%s\",\"mac\":\"%s\",\"ip\":\"%s\","
                     "\"token\":\"%s\"}",
                     name, s_mac_str, s_ip, POI_DISCOVER_TOKEN);
    if (n <= 0) return false;

    esp_http_client_config_t cfg = {
        .url = BEACON_URL,
        .method = HTTP_METHOD_POST,
        .cert_pem = (const char *)ca_isrg_root_x1_pem,
        .timeout_ms = 10000,
        .buffer_size = 512,
        .buffer_size_tx = 512,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;

    esp_http_client_set_header(c, "Content-Type", "application/json");
    bool ok = false;
    if (esp_http_client_open(c, n) == ESP_OK) {
        ok = esp_http_client_write(c, body, n) == n;
        if (ok) ok = esp_http_client_fetch_headers(c) >= 0;
        if (ok) ok = esp_http_client_get_status_code(c) == 200;
    }
    esp_http_client_cleanup(c);
    return ok;
}
#endif /* POI_BEACON */

static void wifi_task(void *arg)
{
    (void)arg;

#if POI_WIFI_AP_FIRST && POI_WIFI_SETUP_AP
    /* Optional autoconfig: on a fresh poi (nothing saved in NVS) bring up
     * the setup AP right away so the owner can configure Wi-Fi from the
     * control page instead of waiting for the compiled-in join to fail. */
    const bool ap_first = !s_creds_saved;
#else
    const bool ap_first = false;
#endif

    if (ap_first) {
        ESP_LOGI(TAG, "AP-first setup: starting setup AP; "
                      "configure Wi-Fi on the control page");
        start_ap();
    } else if (s_ssid[0]) {
        s_ap_mode = false;
        wifi_config_t wc = { 0 };
        copy_str((char *)wc.sta.ssid, sizeof wc.sta.ssid, s_ssid);
        copy_str((char *)wc.sta.password, sizeof wc.sta.password, s_pass);
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
        wc.sta.pmf_cfg.capable = true;
        wc.sta.pmf_cfg.required = false;

        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_set_config(WIFI_IF_STA, &wc);
        esp_wifi_start();

        ESP_LOGI(TAG, "joining \"%s\"...", s_ssid);
        for (int i = 0; i < 150 && !s_connected; i++)
            vTaskDelay(pdMS_TO_TICKS(100));

        if (!s_connected) {
#if POI_WIFI_SETUP_AP
            ESP_LOGW(TAG, "could not join \"%s\"; starting setup AP", s_ssid);
            esp_wifi_stop();
            start_ap();
#else
            ESP_LOGW(TAG, "could not join \"%s\"; staying in station mode and retrying", s_ssid);
#endif
        }
    } else {
#if POI_WIFI_SETUP_AP
        ESP_LOGI(TAG, "no saved network; starting setup AP");
        start_ap();
#else
        ESP_LOGE(TAG, "no Wi-Fi credentials; set POI_WIFI_SSID and POI_WIFI_PASS in main/net.c");
#endif
    }

    while (1) {
        if (s_restart_at && (int32_t)(now_ms() - s_restart_at) >= 0) {
            ESP_LOGI(TAG, "restarting");
            esp_restart();
        }
#if POI_BEACON
        if (s_connected && !s_suspended) {
            uint32_t iv_s = s_beacon_ok ? BEACON_IV_OK_S : BEACON_IV_RETRY_S;
            /* s_beacon_last == 0: new lease (or boot) — announce at once */
            if (s_beacon_last == 0 ||
                (uint32_t)(now_ms() - s_beacon_last) >= iv_s * 1000u) {
                s_beacon_last = now_ms();
                bool was = s_beacon_ok;
                s_beacon_ok = beacon_send();
                if (s_beacon_ok && !was)
                    ESP_LOGI(TAG, "discovery: announced %s (%s)", s_ip, s_name);
            }
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

/* ------------------------------------------------------------------ */
/* UDP live broadcast receiver                                         */
/* ------------------------------------------------------------------ */

static void ensure_live(void)
{
    poi_settings_t st;
    poi_settings_copy(&st);
    if (st.mode != MODE_LIVE) poi_set_mode(MODE_LIVE);
}

static void udp_close(void)
{
    int fd = s_udp_sock;
    if (fd >= 0) {
        s_udp_sock = -1;
        close(fd);
    }
}

static void udp_open(void)
{
    if (s_udp_sock >= 0) return;

    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        ESP_LOGW(TAG, "udp socket failed: errno %d", errno);
        return;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct timeval tv = { .tv_sec = 0, .tv_usec = 400000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(UDP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        ESP_LOGW(TAG, "udp bind %d failed: errno %d", UDP_PORT, errno);
        close(fd);
        return;
    }
    s_udp_sock = fd;
    ESP_LOGI(TAG, "listening for live pixels on udp/%d", UDP_PORT);
}

static inline uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void udp_task(void *arg)
{
    (void)arg;
    static uint8_t pkt[256];

    while (1) {
        int fd = s_udp_sock;
        if (fd < 0) {
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }

        struct sockaddr_in from;
        socklen_t flen = sizeof from;
        int n = recvfrom(fd, pkt, sizeof pkt, 0, (struct sockaddr *)&from, &flen);
        uint32_t t = now_ms();

        if (s_udp_live && (t - s_udp_last) > 1500) s_udp_live = false;
        if (n <= 0) continue;

        int off, count;
        uint32_t seq = 0;
        if (n >= 9 && memcmp(pkt, UDP_MAGIC, 4) == 0) {
            /* Header: "POI1" (4) + le32 seq (4) + count (1) = 9 bytes,
             * then count*3 RGB bytes. (The old code read the count from
             * pkt[6] with off=7 — that is inside the seq field, so every
             * POI1 packet was rejected.) */
            seq = le32(pkt + 4);
            count = pkt[8];
            off = 9;
        } else if (n >= 3 && (n % 3) == 0) {
            /* Bare RGB frames are accepted too (one pixel per 3 bytes). */
            count = n / 3;
            off = 0;
        } else {
            continue;
        }

        if (count <= 0 || count > LED_COUNT || n < off + count * 3) continue;

        if (!s_udp_live) {
            ensure_live();
            s_udp_live = true;
        }
        s_udp_last = t;
        poi_live_submit(pkt + off, count, seq, t);
    }
}

/* ------------------------------------------------------------------ */
/* HTTP control page and REST API                                      */
/* ------------------------------------------------------------------ */

static esp_err_t root_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)index_html_start,
                           (ssize_t)(index_html_end - index_html_start));
}

static size_t state_json(char *b, size_t cap)
{
    poi_settings_t st;
    poi_settings_copy(&st);

    uint32_t now = now_ms();
    float v = poi_battery_voltage();
    uint32_t live_age = poi_live_age_ms(now);

    int rssi = 0;
    if (s_connected) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) rssi = ap.rssi;
    }

    char ssid[100];
    json_escape(ssid, sizeof ssid, s_ssid);

    size_t off = 0;
    addf(b, cap, &off,
         "{\"name\":\"%s\",\"ip\":\"%s\",\"ap\":%d,\"ssid\":\"%s\",\"rssi\":%d,"
         "\"mode\":%u,\"modeName\":\"%s\",\"pal\":%u,\"palName\":\"%s\","
         "\"bri\":%u,\"speed\":%u,\"auto\":%u,\"leds\":%u,\"base\":\"%02x%02x%02x\","
         "\"batt\":%.2f,\"fps\":%u,\"uptime\":%u,\"live\":%d,\"liveAge\":%u,"
         "\"battOff\":%u,\"ledsMax\":%u,\"ver\":\"1.0\"",
         s_name, s_ip, s_ap_mode ? 1 : 0, ssid, rssi,
         (unsigned)st.mode, poi_mode_name(st.mode),
         (unsigned)st.palette, poi_palette_name(st.palette),
         (unsigned)st.brightness, (unsigned)st.speed, (unsigned)st.auto_sec,
         (unsigned)st.leds,
         (unsigned)st.base_r, (unsigned)st.base_g, (unsigned)st.base_b,
         (v >= 2.5f) ? (double)v : 0.0,
         (unsigned)poi_fps(), (unsigned)poi_uptime_s(),
         poi_live_active(now) ? 1 : 0, (unsigned)live_age,
         (unsigned)st.batt_off, (unsigned)LED_COUNT);

    addf(b, cap, &off, ",\"modes\":[");
    for (int i = 0; i < MODE_COUNT; i++)
        addf(b, cap, &off, "%s\"%s\"", i ? "," : "", poi_mode_name((uint8_t)i));

    addf(b, cap, &off, "],\"palettes\":[");
    for (int i = 0; i < PALETTE_COUNT; i++)
        addf(b, cap, &off, "%s\"%s\"", i ? "," : "", poi_palette_name((uint8_t)i));
    addf(b, cap, &off, "]}");

    return off;
}

static esp_err_t state_get(httpd_req_t *req)
{
    char json[2048];
    state_json(json, sizeof json);
    return reply_json(req, json);
}

static bool parse_hex_color(const char *s, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if (*s == '#') s++;
    size_t n = strlen(s);
    if (n < 6) return false;
    char tmp[7];
    memcpy(tmp, s, 6);
    tmp[6] = 0;
    char *end = NULL;
    unsigned long v = strtoul(tmp, &end, 16);
    if (end != tmp + 6) return false;
    *r = (uint8_t)(v >> 16);
    *g = (uint8_t)(v >> 8);
    *b = (uint8_t)v;
    return true;
}

static esp_err_t set_get(httpd_req_t *req)
{
    char q[384];
    if (!query_get(req, q, sizeof q)) return reply_ok(req);

    char v[24];
    if (query_str(q, "bri", v, sizeof v)) poi_set_brightness((uint8_t)clamp_i(atoi(v), 0, 255));
    if (query_str(q, "leds", v, sizeof v)) poi_set_leds((uint8_t)clamp_i(atoi(v), 1, LED_COUNT));
    if (query_str(q, "speed", v, sizeof v)) poi_set_speed((uint8_t)clamp_i(atoi(v), 1, 255));
    if (query_str(q, "mode", v, sizeof v)) {
        int mode = clamp_i(atoi(v), 0, MODE_COUNT - 1);
        poi_set_mode((uint8_t)mode);
        if (mode != MODE_LIVE) {
            s_ws_live = false;
            s_udp_live = false;
        }
    }
    if (query_str(q, "pal", v, sizeof v)) poi_set_palette((uint8_t)clamp_i(atoi(v), 0, PALETTE_COUNT - 1));
    if (query_str(q, "auto", v, sizeof v)) poi_set_auto((uint8_t)clamp_i(atoi(v), 0, 120));
    if (query_str(q, "batt", v, sizeof v)) poi_set_batt_off(atoi(v) ? 1 : 0);
    if (query_str(q, "base", v, sizeof v)) {
        uint8_t r, g, b;
        url_decode(v);              /* accept both "ff3b30" and a URL-encoded "#ff3b30" */
        if (parse_hex_color(v, &r, &g, &b)) poi_set_base(r, g, b);
    }
    return reply_ok(req);
}

static esp_err_t flash_get(httpd_req_t *req)
{
    char q[256], v[24];
    int r = 255, g = 255, b = 255, ms = 250, style = 0, level = 255;
    if (query_get(req, q, sizeof q)) {
        if (query_str(q, "r", v, sizeof v)) r = atoi(v);
        if (query_str(q, "g", v, sizeof v)) g = atoi(v);
        if (query_str(q, "b", v, sizeof v)) b = atoi(v);
        if (query_str(q, "ms", v, sizeof v)) ms = atoi(v);
        if (query_str(q, "style", v, sizeof v)) style = atoi(v);
        if (query_str(q, "level", v, sizeof v)) level = atoi(v);
    }
    poi_flash((uint8_t)clamp_i(r, 0, 255), (uint8_t)clamp_i(g, 0, 255),
              (uint8_t)clamp_i(b, 0, 255), (uint16_t)clamp_i(ms, 10, 10000),
              (uint8_t)(style ? 1 : 0), (uint8_t)clamp_i(level, 0, 255));
    return reply_ok(req);
}

static esp_err_t identify_get(httpd_req_t *req)
{
    char q[256], v[24];
    int r = 255, g = 255, b = 255, ms = 100, blinks = 3;
    if (query_get(req, q, sizeof q)) {
        if (query_str(q, "r", v, sizeof v)) r = atoi(v);
        if (query_str(q, "g", v, sizeof v)) g = atoi(v);
        if (query_str(q, "b", v, sizeof v)) b = atoi(v);
        if (query_str(q, "ms", v, sizeof v)) ms = atoi(v);
        if (query_str(q, "blinks", v, sizeof v)) blinks = atoi(v);
    }
    poi_identify((uint8_t)clamp_i(r, 0, 255), (uint8_t)clamp_i(g, 0, 255),
                 (uint8_t)clamp_i(b, 0, 255), (uint16_t)clamp_i(ms, 20, 2000),
                 (uint8_t)clamp_i(blinks, 1, 20));
    return reply_ok(req);
}

static esp_err_t blank_get(httpd_req_t *req)
{
    char q[128], v[24];
    int ms = 250;
    if (query_get(req, q, sizeof q) && query_str(q, "ms", v, sizeof v)) ms = atoi(v);
    poi_blank((uint32_t)clamp_i(ms, 0, 60000));
    return reply_ok(req);
}

static esp_err_t clear_get(httpd_req_t *req)
{
    poi_clear_overlays();
    return reply_ok(req);
}

static esp_err_t wifi_get(httpd_req_t *req)
{
    char q[256], ssid[33], pass[65];
    if (!query_get(req, q, sizeof q)) return reply_error(req, "missing ssid");
    if (!query_str(q, "ssid", ssid, sizeof ssid)) return reply_error(req, "missing ssid");
    if (!query_str(q, "pass", pass, sizeof pass)) pass[0] = 0;
    url_decode(ssid);
    url_decode(pass);
    if (!ssid[0]) return reply_error(req, "empty ssid");

    wifi_credentials_save(ssid, pass);
    copy_str(s_ssid, sizeof s_ssid, ssid);
    copy_str(s_pass, sizeof s_pass, pass);
    s_restart_at = now_ms() + 700;
    ESP_LOGI(TAG, "saving \"%s\" and restarting", ssid);
    return reply_json(req, "{\"ok\":1,\"restart\":1}");
}

static esp_err_t scan_get(httpd_req_t *req)
{
    wifi_scan_config_t sc = { 0 };
    esp_err_t err = esp_wifi_scan_start(&sc, true);
    if (err != ESP_OK) {
        char msg[96];
        snprintf(msg, sizeof msg, "scan failed: %s", esp_err_to_name(err));
        return reply_error(req, msg);
    }

    uint16_t num = 0;
    esp_wifi_scan_get_ap_num(&num);
    if (num > 24) num = 24;
    if (num == 0) return reply_json(req, "{\"ok\":1,\"aps\":[]}");

    wifi_ap_record_t *recs = calloc(num, sizeof *recs);
    if (!recs) return reply_error(req, "out of memory");
    uint16_t got = num;
    esp_wifi_scan_get_ap_records(&got, recs);

    size_t cap = 64 + (size_t)got * 120;
    char *json = malloc(cap);
    if (!json) {
        free(recs);
        return reply_error(req, "out of memory");
    }

    size_t off = 0;
    addf(json, cap, &off, "{\"ok\":1,\"aps\":[");
    for (int i = 0; i < got; i++) {
        char ssid[100];
        json_escape(ssid, sizeof ssid, (const char *)recs[i].ssid);
        addf(json, cap, &off, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"auth\":%d}",
             i ? "," : "", ssid, recs[i].rssi, (int)recs[i].authmode);
    }
    addf(json, cap, &off, "]}");

    esp_err_t r = reply_json(req, json);
    free(json);
    free(recs);
    return r;
}

static esp_err_t reboot_get(httpd_req_t *req)
{
    s_restart_at = now_ms() + 500;
    return reply_json(req, "{\"ok\":1,\"restart\":1}");
}

static esp_err_t sleep_get(httpd_req_t *req)
{
    poi_trigger_shutdown();
    return reply_ok(req);
}

static esp_err_t reset_get(httpd_req_t *req)
{
    ns_erase("poi");
    ns_erase(WIFI_NS);
    s_restart_at = now_ms() + 700;
    return reply_json(req, "{\"ok\":1,\"restart\":1}");
}

/* ------------------------------------------------------------------ */
/* WebSocket                                                           */
/* ------------------------------------------------------------------ */

static void ws_text(const char *s, size_t len)
{
    int n1, n2, n3, n4, n5, n6, got;

    switch (s[0]) {
    case 'B':
        if (sscanf(s + 1, "%d %d %d", &n1, &n2, &n3) == 3)
            poi_set_base((uint8_t)clamp_i(n1, 0, 255), (uint8_t)clamp_i(n2, 0, 255),
                         (uint8_t)clamp_i(n3, 0, 255));
        break;
    case 'M':
        if (!strncmp(s + 1, " mirror", 7) || !strcmp(s + 1, "mirror")) {
            poi_set_mode(MODE_MIRROR);
            s_ws_live = false;
        } else if (!strncmp(s + 1, " live", 5) || !strcmp(s + 1, "live")) {
            poi_set_mode(MODE_LIVE);
            s_ws_live = true;
        } else if (sscanf(s + 1, "%d", &n1) == 1) {
            n1 = clamp_i(n1, 0, MODE_COUNT - 1);
            poi_set_mode((uint8_t)n1);
            s_ws_live = (n1 == MODE_LIVE);
        }
        break;
    case 'P':
        if (sscanf(s + 1, "%d", &n1) == 1)
            poi_set_palette((uint8_t)clamp_i(n1, 0, PALETTE_COUNT - 1));
        break;
    case 'L':
        if (sscanf(s + 1, "%d", &n1) == 1)
            poi_set_brightness((uint8_t)clamp_i(n1, 0, 255));
        break;
    case 'N':
        if (sscanf(s + 1, "%d", &n1) == 1)
            poi_set_leds((uint8_t)clamp_i(n1, 1, LED_COUNT));
        break;
    case 'S':
        if (sscanf(s + 1, "%d", &n1) == 1)
            poi_set_speed((uint8_t)clamp_i(n1, 1, 255));
        break;
    case 'A':
        if (sscanf(s + 1, "%d", &n1) == 1)
            poi_set_auto((uint8_t)clamp_i(n1, 0, 120));
        break;
    case 'F':
        n5 = 0; n6 = 255;
        n1 = n2 = n3 = 255; n4 = 250;
        got = sscanf(s + 1, "%d %d %d %d %d %d", &n1, &n2, &n3, &n4, &n5, &n6);
        if (got >= 4)
            poi_flash((uint8_t)clamp_i(n1, 0, 255), (uint8_t)clamp_i(n2, 0, 255),
                      (uint8_t)clamp_i(n3, 0, 255), (uint16_t)clamp_i(n4, 10, 10000),
                      (uint8_t)(n5 ? 1 : 0), (uint8_t)clamp_i(n6, 0, 255));
        break;
    case 'I':
        n4 = 100; n5 = 3;
        n1 = n2 = n3 = 255;
        got = sscanf(s + 1, "%d %d %d %d %d", &n1, &n2, &n3, &n4, &n5);
        if (got >= 3)
            poi_identify((uint8_t)clamp_i(n1, 0, 255), (uint8_t)clamp_i(n2, 0, 255),
                         (uint8_t)clamp_i(n3, 0, 255), (uint16_t)clamp_i(n4, 20, 2000),
                         (uint8_t)clamp_i(n5, 1, 20));
        break;
    case 'Z':
        if (sscanf(s + 1, "%d", &n1) == 1)
            poi_blank((uint32_t)clamp_i(n1, 0, 60000));
        break;
    case 'X':
        poi_clear_overlays();
        break;
    case 'R':
        poi_release();
        s_ws_live = false;
        break;
    default:
        break;
    }
    (void)len;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        if (httpd_ws_get_fd_info(req->handle, httpd_req_to_sockfd(req)) == HTTPD_WS_CLIENT_WEBSOCKET)
            ESP_LOGI(TAG, "websocket client connected");
        return ESP_OK;
    }

    httpd_ws_frame_t pkt = { 0 };
    esp_err_t err = httpd_ws_recv_frame(req, &pkt, 0);
    if (err != ESP_OK) return err;
    if (pkt.len == 0) return ESP_OK;
    if (pkt.len > 1024) {
        ESP_LOGW(TAG, "dropping oversized websocket frame (%u bytes)", (unsigned)pkt.len);
        return ESP_OK;
    }
    if (pkt.type != HTTPD_WS_TYPE_TEXT && pkt.type != HTTPD_WS_TYPE_BINARY)
        return ESP_OK;

    uint8_t *buf = calloc(1, pkt.len + 1);
    if (!buf) return ESP_ERR_NO_MEM;
    pkt.payload = buf;
    err = httpd_ws_recv_frame(req, &pkt, pkt.len);
    if (err != ESP_OK) {
        free(buf);
        return err;
    }

    if (pkt.type == HTTPD_WS_TYPE_BINARY) {
        if (pkt.len >= 2) {
            int n = buf[1];
            if (n > 0 && n <= LED_COUNT && pkt.len >= (size_t)(2 + n * 3)) {
                if (!s_ws_live) {
                    ensure_live();
                    s_ws_live = true;
                }
                poi_live_submit(buf + 2, n, ++s_ws_seq, now_ms());
            }
        }
    } else {
        buf[pkt.len] = 0;
        ws_text((const char *)buf, pkt.len);

        httpd_ws_frame_t out = {
            .type = HTTPD_WS_TYPE_TEXT,
            .payload = (uint8_t *)"ok",
            .len = 2,
        };
        httpd_ws_send_frame(req, &out);
    }

    free(buf);
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Server setup                                                        */
/* ------------------------------------------------------------------ */

static void reg(const char *uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t *))
{
    httpd_uri_t u = {
        .uri = uri,
        .method = method,
        .handler = fn,
        .user_ctx = NULL,
    };
    esp_err_t err = httpd_register_uri_handler(s_httpd, &u);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "registering %s failed: %s", uri, esp_err_to_name(err));
}

static void http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 20;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 6;
    cfg.send_wait_timeout = 6;

    esp_err_t err = httpd_start(&s_httpd, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "http server start failed: %s", esp_err_to_name(err));
        s_httpd = NULL;
        return;
    }

    reg("/",            HTTP_GET, root_get);
    reg("/api/state",   HTTP_GET, state_get);
    reg("/api/set",     HTTP_GET, set_get);
    reg("/api/flash",   HTTP_GET, flash_get);
    reg("/api/identify",HTTP_GET, identify_get);
    reg("/api/blank",   HTTP_GET, blank_get);
    reg("/api/clear",   HTTP_GET, clear_get);
    reg("/api/wifi",    HTTP_GET, wifi_get);
    reg("/api/scan",    HTTP_GET, scan_get);
    reg("/api/reboot",  HTTP_GET, reboot_get);
    reg("/api/sleep",   HTTP_GET, sleep_get);
    reg("/api/reset",   HTTP_GET, reset_get);

    httpd_uri_t ws = {
        .uri = "/ws",
        .method = HTTP_GET,
        .handler = ws_handler,
        .user_ctx = NULL,
        .is_websocket = true,
        .handle_ws_control_frames = false,
        .supported_subprotocol = NULL,
    };
    err = httpd_register_uri_handler(s_httpd, &ws);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "registering /ws failed: %s", esp_err_to_name(err));
}

/* ------------------------------------------------------------------ */
/* Init / sleep                                                        */
/* ------------------------------------------------------------------ */

void net_init(void)
{
    wifi_credentials_load();

    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_name, sizeof s_name, "Poi-%02X%02X", mac[4], mac[5]);
    snprintf(s_ap_ssid, sizeof s_ap_ssid, "PoiSetup-%02X%02X", mac[4], mac[5]);
    snprintf(s_mac_str, sizeof s_mac_str, "%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        ESP_ERROR_CHECK(err);

    s_netif_sta = esp_netif_create_default_wifi_sta();
    s_netif_ap  = esp_netif_create_default_wifi_ap();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event, NULL, NULL));

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_ps(WIFI_PS_NONE);      /* low latency for live pixels */

    http_start();
    udp_open();

    xTaskCreate(wifi_task,       "poi_wifi", 4096, NULL, 4, NULL);
    xTaskCreate(udp_task,        "poi_udp",  4096, NULL, 5, NULL);
}

void net_suspend(void)
{
    if (s_suspended) return;
    s_suspended = true;
    udp_close();
    esp_wifi_stop();
    ESP_LOGI(TAG, "wifi stopped for sleep");
}

void net_resume(void)
{
    if (!s_suspended) return;
    s_suspended = false;
    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK)
        ESP_LOGW(TAG, "wifi restart failed: %s", esp_err_to_name(err));
    udp_open();
    ESP_LOGI(TAG, "wifi resumed");
}
