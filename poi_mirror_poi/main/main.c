#include <math.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "led_strip.h"

#include "poi.h"
#include "animations.h"
#include "net.h"

static const char *TAG = "wifi_poi";

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

static poi_settings_t s_set = {
    .brightness = 180,
    .speed      = 128,
    .mode       = 1,       /* Rainbow */
    .palette    = 0,
    .auto_sec   = 0,
    .leds       = LED_COUNT,
    .base_r     = 0,
    .base_g     = 255,
    .base_b     = 0,
    .batt_off   = 0,
};

static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_adc_lock;

static bool     s_dirty;
static int64_t  s_dirty_us;
static uint8_t  s_prev_mode = 1;

/* Mirror overlays */
static poi_flash_t    s_flash;
static uint32_t       s_flash_at;
static poi_identify_t s_ident;
static uint32_t       s_ident_at;
static uint32_t       s_blank_until;

/* Live pixel frames: a two-buffer hand-off. */
static uint8_t  s_live[2][LED_COUNT * 3];
static int      s_live_idx;
static int      s_live_n;
static uint32_t s_live_seq;
static uint32_t s_live_at;
static bool     s_live_have;

/* Housekeeping */
#if !LED_TYPE_APA102
static led_strip_handle_t s_strip;   /* WS2812 (RMT) driver handle */
#endif
/* LED driver abstraction: WS2812 (RMT) or APA102/SK9822 (SPI), see poi.h */
void poi_init(void);
void poi_set_pixel(int i, uint8_t r, uint8_t g, uint8_t b);
void poi_clear(void);
void poi_refresh(void);
static adc_oneshot_unit_handle_t s_adc;
static volatile float s_batt_v;
static volatile uint32_t s_fps;
static uint32_t s_boot_ms;
static uint32_t s_last_auto_ms;
static float s_anim_t;
static uint32_t s_btn_ignore_until;
static bool s_shutdown_started;
static bool s_shutdown;
static int s_display;              /* 0 none, 1 battery, 2 shutdown */
static uint32_t s_display_until;

static inline uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

uint32_t poi_uptime_s(void)
{
    return (now_ms() - s_boot_ms) / 1000;
}

uint32_t poi_fps(void)
{
    return s_fps;
}

/* ------------------------------------------------------------------ */
/* Locking / basic settings                                            */
/* ------------------------------------------------------------------ */

void poi_state_lock(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
}

void poi_state_unlock(void)
{
    if (s_lock) xSemaphoreGive(s_lock);
}

void poi_settings_copy(poi_settings_t *out)
{
    poi_state_lock();
    *out = s_set;
    poi_state_unlock();
}

void poi_mark_dirty(void)
{
    /* Caller may or may not already hold the lock. */
    s_dirty = true;
    s_dirty_us = esp_timer_get_time();
}

void poi_set_mode(uint8_t mode)
{
    if (mode >= MODE_COUNT) return;
    poi_state_lock();
    if (mode == MODE_MIRROR && s_set.mode != MODE_MIRROR) s_prev_mode = s_set.mode;
    s_set.mode = mode;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_release(void)
{
    poi_state_lock();
    if (s_set.mode == MODE_MIRROR) s_set.mode = s_prev_mode;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_palette(uint8_t palette)
{
    if (palette >= PALETTE_COUNT) return;
    poi_state_lock();
    s_set.palette = palette;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_brightness(uint8_t value)
{
    poi_state_lock();
    s_set.brightness = value;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_leds(uint8_t value)
{
    if (value < 1) value = 1;
    if (value > LED_COUNT) value = LED_COUNT;
    poi_state_lock();
    s_set.leds = value;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_speed(uint8_t value)
{
    if (value == 0) value = 1;
    poi_state_lock();
    s_set.speed = value;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_auto(uint8_t seconds)
{
    poi_state_lock();
    s_set.auto_sec = seconds;
    s_last_auto_ms = now_ms();
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_base(uint8_t r, uint8_t g, uint8_t b)
{
    poi_state_lock();
    s_set.base_r = r;
    s_set.base_g = g;
    s_set.base_b = b;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_set_batt_off(uint8_t on)
{
    poi_state_lock();
    s_set.batt_off = on ? 1 : 0;
    poi_state_unlock();
    poi_mark_dirty();
}

void poi_next_mode(void)
{
    poi_state_lock();
    s_set.mode = (s_set.mode + 1) % MODE_COUNT;
    if (s_set.mode == MODE_MIRROR) s_prev_mode = (s_set.mode + MODE_COUNT - 1) % MODE_COUNT;
    poi_state_unlock();
    poi_mark_dirty();
    ESP_LOGI(TAG, "mode -> %s", poi_mode_name(s_set.mode));
}

void poi_next_palette(void)
{
    poi_state_lock();
    s_set.palette = (s_set.palette + 1) % PALETTE_COUNT;
    poi_state_unlock();
    poi_mark_dirty();
    ESP_LOGI(TAG, "palette -> %s", poi_palette_name(s_set.palette));
}

const char *poi_mode_name(uint8_t mode)
{
    if (mode < ANIM_COUNT) return ANIMS[mode].name;
    if (mode == MODE_MIRROR) return "Mirror";
    if (mode == MODE_LIVE) return "Live";
    return "?";
}

const char *poi_palette_name(uint8_t palette)
{
    if (palette < PALETTE_COUNT) return PALETTES[palette].name;
    return "?";
}

/* ------------------------------------------------------------------ */
/* NVS                                                                 */
/* ------------------------------------------------------------------ */

#define NVS_NS "poi"

static void settings_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "bright", &s_set.brightness);
    nvs_get_u8(h, "speed",  &s_set.speed);
    nvs_get_u8(h, "mode",   &s_set.mode);
    nvs_get_u8(h, "pal",    &s_set.palette);
    nvs_get_u8(h, "auto",   &s_set.auto_sec);
    nvs_get_u8(h, "leds",   &s_set.leds);
    nvs_get_u8(h, "battoff", &s_set.batt_off);
    uint32_t base = 0;
    if (nvs_get_u32(h, "base", &base) == ESP_OK) {
        s_set.base_r = (base >> 16) & 0xFF;
        s_set.base_g = (base >> 8) & 0xFF;
        s_set.base_b = base & 0xFF;
    }
    nvs_close(h);

    if (s_set.speed == 0) s_set.speed = 128;
    if (s_set.mode >= MODE_COUNT) s_set.mode = 1;
    if (s_set.palette >= PALETTE_COUNT) s_set.palette = 0;
    if (s_set.auto_sec > 120) s_set.auto_sec = 0;
    if (s_set.leds < 1 || s_set.leds > LED_COUNT) s_set.leds = LED_COUNT;
    s_prev_mode = (s_set.mode == MODE_MIRROR) ? 1 : s_set.mode;
}

void poi_save_now(void)
{
    poi_settings_t st;
    poi_settings_copy(&st);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs open for save failed: %s", esp_err_to_name(err));
        return;
    }
    nvs_set_u8(h, "bright", st.brightness);
    nvs_set_u8(h, "speed",  st.speed);
    nvs_set_u8(h, "mode",   st.mode);
    nvs_set_u8(h, "pal",    st.palette);
    nvs_set_u8(h, "auto",   st.auto_sec);
    nvs_set_u8(h, "leds",   st.leds);
    nvs_set_u8(h, "battoff", st.batt_off);
    nvs_set_u32(h, "base", ((uint32_t)st.base_r << 16) | ((uint32_t)st.base_g << 8) | st.base_b);
    err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) s_dirty = false;
}

static void settings_task(void *arg)
{
    (void)arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (s_dirty && (esp_timer_get_time() - s_dirty_us) > 2000000) {
            poi_save_now();
        }
    }
}

/* ------------------------------------------------------------------ */
/* Battery                                                             */
/* ------------------------------------------------------------------ */

float poi_battery_voltage(void)
{
    return s_batt_v;
}

void poi_battery_refresh(void)
{
    if (!s_adc) return;
    if (s_adc_lock) xSemaphoreTake(s_adc_lock, portMAX_DELAY);
    int sum = 0, good = 0;
    for (int i = 0; i < 16; i++) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, BATTERY_ADC_CHANNEL, &raw) == ESP_OK) {
            sum += raw;
            good++;
        }
    }
    if (s_adc_lock) xSemaphoreGive(s_adc_lock);
    if (!good) return;
    float pin = ((sum / (float)good) * BATTERY_SCALING) / 4095.0f;
    s_batt_v = pin * BATTERY_DIVIDER;
}

static void battery_task(void *arg)
{
    (void)arg;
    int low = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(15000));
        poi_battery_refresh();
        poi_settings_t st;
        poi_settings_copy(&st);
        float v = s_batt_v;
        /* A missing/floating battery channel often reads near zero; only act on
         * a plausible LiPo voltage.  Auto-off is opt-in. */
        if (st.batt_off && v > 2.50f && v < 3.40f) {
            if (++low >= 3) {
                ESP_LOGW(TAG, "battery low (%.2f V), shutting down", v);
                poi_trigger_shutdown();
                low = 0;
            }
        } else {
            low = 0;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Overlays                                                            */
/* ------------------------------------------------------------------ */

void poi_flash(uint8_t r, uint8_t g, uint8_t b, uint16_t ms, uint8_t style, uint8_t level)
{
    poi_state_lock();
    s_flash.r = r; s_flash.g = g; s_flash.b = b;
    s_flash.ms = ms ? ms : 1;
    s_flash.style = style;
    s_flash.level = level ? level : 255;
    s_flash_at = now_ms();
    poi_state_unlock();
}

void poi_identify(uint8_t r, uint8_t g, uint8_t b, uint16_t ms, uint8_t blinks)
{
    poi_state_lock();
    s_ident.r = r; s_ident.g = g; s_ident.b = b;
    s_ident.ms = ms ? ms : 120;
    s_ident.blinks = blinks ? blinks : 1;
    s_ident_at = now_ms();
    poi_state_unlock();
}

void poi_blank(uint32_t ms)
{
    poi_state_lock();
    s_blank_until = now_ms() + ms;
    poi_state_unlock();
}

void poi_clear_overlays(void)
{
    poi_state_lock();
    s_flash.ms = 0;
    s_ident.blinks = 0;
    s_blank_until = 0;
    poi_state_unlock();
}

/* ------------------------------------------------------------------ */
/* Live pixel frames                                                   */
/* ------------------------------------------------------------------ */

bool poi_live_submit(const uint8_t *rgb, int n, uint32_t seq, uint32_t now)
{
    if (!rgb || n <= 0 || n > LED_COUNT) return false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_live_have && seq != 0 && s_live_seq != 0 &&
        (int32_t)(seq - s_live_seq) <= 0 && (now - s_live_at) < 2000) {
        xSemaphoreGive(s_lock);
        return true;                 /* stale packet */
    }
    int next = 1 - s_live_idx;
    memcpy(s_live[next], rgb, (size_t)n * 3);
    if (n < LED_COUNT) memset(s_live[next] + n * 3, 0, (size_t)(LED_COUNT - n) * 3);
    s_live_n = n;
    s_live_seq = seq;
    s_live_at = now;
    s_live_idx = next;
    s_live_have = true;
    xSemaphoreGive(s_lock);
    return true;
}

bool poi_live_active(uint32_t now)
{
    poi_state_lock();
    bool active = s_live_have && (now - s_live_at) < LIVE_TIMEOUT_MS;
    poi_state_unlock();
    return active;
}

uint32_t poi_live_age_ms(uint32_t now)
{
    poi_state_lock();
    uint32_t age = s_live_have ? (now - s_live_at) : 0xFFFFFFFFu;
    poi_state_unlock();
    return age;
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

static inline uint8_t scale8(uint8_t v, uint8_t s)
{
    return (uint8_t)(((uint16_t)v * s) / 255);
}

static void render_battery(uint8_t *buf, float v, int n)
{
    memset(buf, 0, (size_t)n * 3);
    if (v < 2.5f) {
        /* No battery reading: three blue blinks. */
        int on = ((now_ms() / 250) & 1) == 0;
        if (on) {
            for (int i = 0; i < 3 && i < n; i++) {
                buf[i * 3 + 2] = 70;
            }
        }
        return;
    }
    int leds = (int)((v - 3.30f) * n / (4.20f - 3.30f) + 0.5f);
    if (leds < 1) leds = 1;
    if (leds > n) leds = n;
    uint8_t r = 180, g = 0, b = 0;
    if (v > 3.80f) { r = 0; g = 170; }
    else if (v > 3.60f) { r = 170; g = 140; }
    for (int i = 0; i < leds; i++) {
        buf[i * 3] = r; buf[i * 3 + 1] = g; buf[i * 3 + 2] = b;
    }
}

static void render_mirror(uint32_t now, const poi_settings_t *st, uint8_t *buf, int n)
{
    for (int i = 0; i < n; i++) {
        buf[i * 3]     = st->base_r;
        buf[i * 3 + 1] = st->base_g;
        buf[i * 3 + 2] = st->base_b;
    }

    uint32_t age = now - s_flash_at;
    if (s_flash.ms == 0 || age >= s_flash.ms) return;

    float e = 1.0f - (float)age / (float)s_flash.ms;
    e = e * e;                                   /* quick attack, soft tail */
    int lvl = (int)(s_flash.level * e);
    if (lvl <= 0) return;

    for (int i = 0; i < n; i++) {
        int k = lvl;
        if (s_flash.style == 1) {
            float head = (float)age / (float)s_flash.ms;
            float d = (float)i / (float)(n > 1 ? n - 1 : 1) - head;
            k = (int)(lvl * expf(-d * d * 22.0f));
        }
        if (k <= 0) continue;
        int inv = 255 - k;
        buf[i * 3]     = (uint8_t)((st->base_r * inv + s_flash.r * k) / 255);
        buf[i * 3 + 1] = (uint8_t)((st->base_g * inv + s_flash.g * k) / 255);
        buf[i * 3 + 2] = (uint8_t)((st->base_b * inv + s_flash.b * k) / 255);
    }
}

static void render_identify(uint32_t now, const poi_identify_t *id, uint32_t at, uint8_t *buf, int n)
{
    if (id->blinks == 0) return;
    uint32_t on = id->ms;
    uint32_t gap = on / 2;
    if (gap < 30) gap = 30;
    uint32_t period = on + gap;
    uint32_t age = now - at;
    uint32_t total = (uint32_t)id->blinks * period;
    if (age >= total) return;

    if ((age % period) < on) {
        for (int i = 0; i < n; i++) {
            buf[i * 3] = id->r; buf[i * 3 + 1] = id->g; buf[i * 3 + 2] = id->b;
        }
    } else {
        memset(buf, 0, (size_t)n * 3);
    }
}

/* Caller holds s_lock. */
static void render_live(uint32_t now, uint8_t *buf, int n)
{
    if (s_live_have) memcpy(buf, s_live[s_live_idx], (size_t)LED_COUNT * 3);

    if (s_live_have && (now - s_live_at) < LIVE_TIMEOUT_MS) return;

    /* Live selected but no sender yet: a slow blue dot says "ready". */
    memset(buf, 0, LED_COUNT * 3);
    int i = (now / 180) % n;
    buf[i * 3 + 2] = 60;
}

/* Frame buffer for render_task — only render_task touches it. */
static uint8_t s_frame[LED_COUNT * 3];

static void render_frame(uint32_t now, float dt)
{
    uint8_t *buf = s_frame;
    poi_settings_t st;
    poi_identify_t id;
    uint32_t id_at;
    uint32_t blank_until;
    int display;
    uint32_t display_until;
    bool shutdown;

    xSemaphoreTake(s_lock, portMAX_DELAY);

    /* Auto-rotate the built-in patterns. */
    if (s_set.auto_sec > 0 && s_set.mode < ANIM_COUNT &&
        (now - s_last_auto_ms) >= (uint32_t)s_set.auto_sec * 1000u) {
        s_set.mode = (s_set.mode + 1) % ANIM_COUNT;
        s_last_auto_ms = now;
        poi_mark_dirty();
    }

    st = s_set;
    id = s_ident;
    id_at = s_ident_at;
    blank_until = s_blank_until;
    display = s_display;
    display_until = s_display_until;
    shutdown = s_shutdown;

    int n = st.leds;
    if (n < 1) n = 1;
    if (n > LED_COUNT) n = LED_COUNT;

    if (display != 0 && (int32_t)(now - display_until) >= 0 && !shutdown) {
        s_display = display = 0;
    }

    if (st.mode < ANIM_COUNT) {
        s_anim_t += dt * ((float)st.speed / 128.0f);
        uint8_t pal_i = st.palette < PALETTE_COUNT ? st.palette : 0;
        ANIMS[st.mode].fn(s_anim_t, buf, &PALETTES[pal_i], n);
    } else if (st.mode == MODE_MIRROR) {
        render_mirror(now, &st, buf, n);
    } else {
        render_live(now, buf, n);
    }

    /* Identify blinks sit on top of the current mode. */
    render_identify(now, &id, id_at, buf, n);

    /* Button feedback has the final word, except for an app "blank" request. */
    if (display == 1) {
        render_battery(buf, s_batt_v, n);
    } else if (display == 2) {
        float p = 0.35f + 0.65f * (0.5f + 0.5f * sinf((float)now * 0.020f));
        uint8_t red = (uint8_t)(200.0f * p);
        for (int i = 0; i < n; i++) {
            buf[i * 3] = red; buf[i * 3 + 1] = 0; buf[i * 3 + 2] = 0;
        }
    }

    if (s_blank_until != 0 && (int32_t)(blank_until - now) > 0) {
        memset(buf, 0, (size_t)n * 3);
    }

    /* Pixels past the active count stay dark, including when the count is
     * lowered at runtime: the strip buffer keeps their previous colours. */
    if (n < LED_COUNT)
        memset(buf + n * 3, 0, (size_t)(LED_COUNT - n) * 3);

    uint8_t bright = st.brightness;
    if (display != 0 && bright < 90) bright = 90;   /* keep feedback visible */
    for (int i = 0; i < n * 3; i++) buf[i] = scale8(buf[i], bright);

    /* Flash state is consumed once its time has run out. */
    if (s_flash.ms && (now - s_flash_at) >= s_flash.ms) s_flash.ms = 0;
    if (s_ident.blinks && (now - s_ident_at) >= (uint32_t)s_ident.blinks * (s_ident.ms + s_ident.ms / 2)) {
        s_ident.blinks = 0;
    }
    if (s_blank_until && (int32_t)(s_blank_until - now) <= 0) s_blank_until = 0;

    xSemaphoreGive(s_lock);

    /* Push the pixels OUTSIDE the state lock: if the LED driver ever blocks
     * (e.g. an RMT transmit that never completes), only the strip freezes —
     * httpd workers, settings and the beacon keep being served instead of
     * piling up on s_lock forever (observed as "ping alive, HTTP dead"). */
    for (int i = 0; i < LED_COUNT; i++) {
        poi_set_pixel(i, buf[i * 3], buf[i * 3 + 1], buf[i * 3 + 2]);
    }
    poi_refresh();
}

static void render_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    uint32_t frames = 0, fps_at = now_ms();
    uint32_t last_us = (uint32_t)esp_timer_get_time();

    while (1) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(8));
        uint32_t t = now_ms();
        uint32_t us = (uint32_t)esp_timer_get_time();
        float dt = (float)(us - last_us) / 1000000.0f;
        last_us = us;
        if (dt <= 0.0f || dt > 0.10f) dt = 0.008f;

        render_frame(t, dt);

        frames++;
        if ((t - fps_at) >= 1000) {
            s_fps = frames * 1000u / (t - fps_at);
            frames = 0;
            fps_at = t;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Shutdown / light sleep                                              */
/* ------------------------------------------------------------------ */

static TaskHandle_t s_shutdown_task;
static void shutdown_task(void *arg);

void poi_trigger_shutdown(void)
{
    poi_state_lock();
    if (s_shutdown_started) {
        poi_state_unlock();
        return;
    }
    s_shutdown_started = true;
    s_shutdown = true;
    s_display = 2;
    s_display_until = now_ms() + 60000;
    poi_state_unlock();

    if (!s_shutdown_task) {
        if (xTaskCreate(shutdown_task, "poi_shutdown", 4096, NULL, 5,
                        &s_shutdown_task) != pdPASS) {
            ESP_LOGE(TAG, "could not start shutdown task");
            s_shutdown_task = NULL;
            poi_state_lock();
            s_shutdown_started = false;
            s_shutdown = false;
            s_display = 0;
            poi_state_unlock();
        }
    }
}

/* The LED rail's regulator enable is a digital pad. Light sleep powers the
 * digital domain down, so a plain gpio_set_level(0) is not enough: the pad can
 * float back up and leave the LEDs powered. Hold the pad low for the whole
 * sleep, then release the hold before driving it high again on wake. */
static void regulator_off(void)
{
    gpio_set_direction(REGULATOR_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(REGULATOR_GPIO, 0);
    gpio_hold_en(REGULATOR_GPIO);
}

static void regulator_on(void)
{
    gpio_hold_dis(REGULATOR_GPIO);
    gpio_set_direction(REGULATOR_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(REGULATOR_GPIO, 1);
}

static void enter_light_sleep(void)
{
    uint32_t waited = 0;

    /* Wait for the button to be released so wake-on-press doesn't fire at once. */
    while (gpio_get_level(BUTTON_GPIO) == 0 && waited < 2000) {
        vTaskDelay(pdMS_TO_TICKS(50));
        waited += 50;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    ESP_LOGI(TAG, "entering light sleep");

    /* Kill the 5V rail (and hold it off through sleep), then the radio so the
     * C3 can power down cleanly. */
    regulator_off();
    vTaskDelay(pdMS_TO_TICKS(100));
    net_suspend();

    /* The normal pad pull-up lives in the powered-down domain; keep the pin
     * pulled HIGH during sleep or a low-level wake source fires immediately. */
    gpio_sleep_set_direction(BUTTON_GPIO, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(BUTTON_GPIO, GPIO_PULLUP_ONLY);
    gpio_wakeup_enable(BUTTON_GPIO, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_light_sleep_start();

    /* Woke up: restore the normal input and consume the wake press. */
    gpio_config_t wake_btn = {
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&wake_btn);

    waited = 0;
    while (gpio_get_level(BUTTON_GPIO) == 0 && waited < 2000) {
        vTaskDelay(pdMS_TO_TICKS(50));
        waited += 50;
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    regulator_on();
    net_resume();

    poi_state_lock();
    s_btn_ignore_until = now_ms() + 600;
    s_shutdown = false;
    s_shutdown_started = false;
    s_display = 0;
    s_display_until = 0;
    poi_state_unlock();

    ESP_LOGI(TAG, "woke from light sleep");
}

static void shutdown_task(void *arg)
{
    (void)arg;
    s_display = 2;
    s_display_until = now_ms() + 60000;
    vTaskDelay(pdMS_TO_TICKS(1500));

    poi_save_now();

    xSemaphoreTake(s_lock, portMAX_DELAY);
    poi_clear();
    poi_refresh();
    xSemaphoreGive(s_lock);

    enter_light_sleep();

    poi_state_lock();
    s_shutdown = false;
    s_shutdown_started = false;
    s_display = 0;
    s_display_until = 0;
    poi_state_unlock();

    /* A brief green blink confirms wake. */
    poi_identify(0, 40, 0, 90, 2);
    s_shutdown_task = NULL;
    vTaskDelete(NULL);
}

/* ------------------------------------------------------------------ */
/* Button                                                              */
/* ------------------------------------------------------------------ */

static void button_task(void *arg)
{
    (void)arg;
    bool raw = gpio_get_level(BUTTON_GPIO) == 0;
    bool stable = raw;
    bool down = false;
    bool hold_shown = false;
    bool shutdown_here = false;
    uint32_t change_at = now_ms();
    uint32_t down_at = 0;
    uint32_t release_at = 0;
    int clicks = 0;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10));
        uint32_t t = now_ms();

        poi_state_lock();
        uint32_t ignore = s_btn_ignore_until;
        poi_state_unlock();
        if ((int32_t)(t - ignore) < 0) {
            down = false;
            clicks = 0;
            stable = false;
            raw = false;
            change_at = t;
            continue;
        }

        bool r = gpio_get_level(BUTTON_GPIO) == 0;
        if (r != raw) {
            raw = r;
            change_at = t;
        }
        if ((t - change_at) >= 25 && raw != stable) stable = raw;

        if (stable && !down) {
            down = true;
            down_at = t;
            hold_shown = false;
            shutdown_here = false;
        } else if (stable && down) {
            uint32_t held = t - down_at;
            if (held > 500 && !hold_shown) {
                hold_shown = true;
                poi_battery_refresh();
                poi_state_lock();
                s_display = 1;
                s_display_until = t + 4000;
                poi_state_unlock();
            }
            if (held >= 2000 && !shutdown_here) {
                shutdown_here = true;
                ESP_LOGI(TAG, "long press: shutdown");
                poi_trigger_shutdown();
            }
        } else if (!stable && down) {
            down = false;
            uint32_t held = t - down_at;
            if (held < 500 && !shutdown_here) {
                clicks++;
                release_at = t;
            } else if (!shutdown_here) {
                poi_battery_refresh();
                poi_state_lock();
                s_display = 1;
                s_display_until = t + 2000;
                poi_state_unlock();
            }
        }

        if (clicks > 0 && !down && (t - release_at) > 380) {
            if (clicks == 1) {
                poi_next_mode();
            } else if (clicks == 2) {
                poi_next_palette();
            } else if (clicks == 3) {
                poi_battery_refresh();
                poi_state_lock();
                s_display = 1;
                s_display_until = t + 4000;
                poi_state_unlock();
            }
            clicks = 0;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Init                                                                */
/* ------------------------------------------------------------------ */

/* --- LED driver: WS2812 over RMT, or APA102/SK9822 over SPI ------------- */
#if LED_TYPE_APA102
#include "driver/spi_master.h"
#define APA102_DATA_GPIO    GPIO_NUM_6
#define APA102_CLOCK_GPIO   GPIO_NUM_7
#define APA102_SPI_CLOCK_HZ 10000000 /* lower if wiring is long/unreliable */
static spi_device_handle_t apa_spi;
static uint8_t apa_buf[4 + LED_COUNT * 4 + 4]; /* start frame + pixels + end frame */

void poi_init(void) {
    spi_bus_config_t bus = {
        .mosi_io_num = APA102_DATA_GPIO,
        .miso_io_num = -1,
        .sclk_io_num = APA102_CLOCK_GPIO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = sizeof(apa_buf),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev = {
        .clock_speed_hz = APA102_SPI_CLOCK_HZ,
        .mode = 0,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &apa_spi));
    poi_clear();
    poi_refresh();
}
void poi_set_pixel(int i, uint8_t r, uint8_t g, uint8_t b) {
    if (i < 0 || i >= LED_COUNT) return;
    uint8_t *p = &apa_buf[4 + i * 4];
    p[1] = b; p[2] = g; p[3] = r; /* APA102 wire order is B,G,R */
}
void poi_clear(void) {
    memset(&apa_buf[4], 0, LED_COUNT * 4);
}
void poi_refresh(void) {
    /* Per-pixel brightness is already scaled in software (render_task),
     * so the APA102 global-brightness byte stays at maximum. */
    apa_buf[0] = apa_buf[1] = apa_buf[2] = apa_buf[3] = 0x00; /* start frame */
    for (int i = 0; i < LED_COUNT; i++) apa_buf[4 + i * 4] = 0xFF;
    apa_buf[4 + LED_COUNT * 4] = apa_buf[4 + LED_COUNT * 4 + 1] =
    apa_buf[4 + LED_COUNT * 4 + 2] = apa_buf[4 + LED_COUNT * 4 + 3] = 0xFF; /* end frame */
    spi_transaction_t t = { .length = sizeof(apa_buf) * 8, .tx_buffer = apa_buf };
    ESP_ERROR_CHECK(spi_device_transmit(apa_spi, &t));
}
#else
void poi_init(void) {
    led_strip_config_t cfg = {
        .strip_gpio_num = LED_GPIO,
        .max_leds = LED_COUNT,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .led_model = LED_MODEL_WS2812,
    };
    led_strip_rmt_config_t rmt = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
    };
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&cfg, &rmt, &s_strip));
    poi_clear();
    poi_refresh();
}
void poi_set_pixel(int i, uint8_t r, uint8_t g, uint8_t b) {
    if (i < 0 || i >= LED_COUNT) return;
    led_strip_set_pixel(s_strip, i, r, g, b);
}
void poi_clear(void) { led_strip_clear(s_strip); }
void poi_refresh(void) { led_strip_refresh(s_strip); }
#endif

static void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t unit = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    if (adc_oneshot_new_unit(&unit, &s_adc) != ESP_OK) {
        ESP_LOGW(TAG, "ADC init failed; battery display disabled");
        s_adc = NULL;
        return;
    }
    adc_oneshot_chan_cfg_t ch = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = ADC_ATTEN_DB_12,
    };
    if (adc_oneshot_config_channel(s_adc, BATTERY_ADC_CHANNEL, &ch) != ESP_OK) {
        ESP_LOGW(TAG, "ADC channel %d config failed", BATTERY_ADC_CHANNEL);
    }
}

static void button_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    s_boot_ms = now_ms();
    s_last_auto_ms = s_boot_ms;

    s_lock = xSemaphoreCreateMutex();
    s_adc_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock && s_adc_lock);

    /* Regulator on before anything else, so a fresh boot always lights up. */
    gpio_set_direction(REGULATOR_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(REGULATOR_GPIO, 1);

    settings_load();

    poi_init();
    adc_init();
    button_init();
    poi_battery_refresh();

    net_init();

    xTaskCreate(render_task,    "poi_render",  4096, NULL, 6, NULL);
    xTaskCreate(button_task,    "poi_button",  3072, NULL, 4, NULL);
    xTaskCreate(settings_task,  "poi_settings", 3072, NULL, 3, NULL);
    xTaskCreate(battery_task,   "poi_battery", 3072, NULL, 2, NULL);

    ESP_LOGI(TAG, "ready: %s / %s, %d LEDs (%s) on GPIO%d",
             poi_mode_name(s_set.mode), poi_palette_name(s_set.palette),
             LED_COUNT, LED_TYPE_APA102 ? "APA102" : "WS2812", LED_GPIO);

    poi_identify(0, 30, 0, 90, 2);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
