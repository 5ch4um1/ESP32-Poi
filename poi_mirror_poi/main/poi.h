#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "palettes.h"

/* OpenPixelPoi hardware.
 * LED_COUNT / LED_TYPE_APA102 are compile-time variant switches (see the
 * top-level CMakeLists.txt and the web flasher):
 *   default            20x WS2812 on GPIO6 (RMT)
 *   -DLED_COUNT=25     25x WS2812
 *   -DLED_COUNT=55 -DLED_APA102=1   55x APA102/SK9822 over SPI (data GPIO6,
 *                                   clock GPIO7, "Dot Star" wiring) */
#define LED_GPIO        6
#ifndef LED_COUNT
#define LED_COUNT       20
#endif
#ifndef LED_TYPE_APA102
#define LED_TYPE_APA102 0
#endif
#define BUTTON_GPIO     3
#define REGULATOR_GPIO  20

/* Battery divider: the OpenPixelPoi board uses ADC1 channel 2, as in the
 * original firmware.  (On the C3 that is GPIO2; change this one define if
 * your board samples the divider on a different pin.) */
#define BATTERY_ADC_CHANNEL   2
#define BATTERY_SCALING       3.06f
#define BATTERY_DIVIDER       2.0f

/* Modes 0..13 are the built-in animations (ANIMS). */
#define ANIM_COUNT      14
#define MODE_MIRROR     ANIM_COUNT
#define MODE_LIVE       (ANIM_COUNT + 1)
#define MODE_COUNT      (ANIM_COUNT + 2)

/* Network ports.  The HTTP server also serves the embedded control page. */
#define HTTP_PORT       80
#define UDP_PORT        5005
#define UDP_MAGIC       "POI1"

#define LIVE_MAX_LEDS   LED_COUNT
#define LIVE_TIMEOUT_MS 900

typedef struct {
    uint8_t brightness;   /* 0..255, applied after rendering */
    uint8_t speed;        /* 1..255, 128 = 1x */
    uint8_t mode;         /* 0..MODE_COUNT-1 */
    uint8_t palette;      /* index into PALETTES[] */
    uint8_t auto_sec;     /* 0 = off, else rotate animations every N seconds */
    uint8_t leds;         /* 1..LED_COUNT, number of strip pixels in use */
    uint8_t base_r;       /* mirror mode base colour */
    uint8_t base_g;
    uint8_t base_b;
    uint8_t batt_off;     /* 1 = shut down on a low battery */
} poi_settings_t;

typedef struct {
    uint8_t r, g, b;
    uint16_t ms;
    uint8_t style;        /* 0 = solid decay, 1 = travelling band */
    uint8_t level;        /* 0..255 */
} poi_flash_t;

typedef struct {
    uint8_t r, g, b;
    uint16_t ms;
    uint8_t blinks;
} poi_identify_t;

/* Live pixel frame, RGB order (the strip driver handles GRB). */
bool poi_live_submit(const uint8_t *rgb, int n, uint32_t seq, uint32_t now_ms);
bool poi_live_active(uint32_t now_ms);
uint32_t poi_live_age_ms(uint32_t now_ms);

/* Settings / state */
void poi_state_lock(void);
void poi_state_unlock(void);
void poi_settings_copy(poi_settings_t *out);
void poi_set_mode(uint8_t mode);
void poi_set_palette(uint8_t palette);
void poi_set_brightness(uint8_t value);
void poi_set_leds(uint8_t value);
void poi_set_speed(uint8_t value);
void poi_set_auto(uint8_t seconds);
void poi_set_base(uint8_t r, uint8_t g, uint8_t b);
void poi_set_batt_off(uint8_t on);
void poi_next_mode(void);
void poi_next_palette(void);
void poi_release(void);
void poi_mark_dirty(void);
void poi_save_now(void);

/* Mirror / overlay effects */
void poi_flash(uint8_t r, uint8_t g, uint8_t b, uint16_t ms, uint8_t style, uint8_t level);
void poi_identify(uint8_t r, uint8_t g, uint8_t b, uint16_t ms, uint8_t blinks);
void poi_blank(uint32_t ms);
void poi_clear_overlays(void);

/* Buttons / housekeeping */
void poi_trigger_shutdown(void);
float poi_battery_voltage(void);
void poi_battery_refresh(void);
uint32_t poi_uptime_s(void);
uint32_t poi_fps(void);
const char *poi_mode_name(uint8_t mode);
const char *poi_palette_name(uint8_t palette);
