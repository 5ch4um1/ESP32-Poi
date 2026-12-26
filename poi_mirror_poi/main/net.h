#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Network layer: Wi-Fi station with a setup access-point fallback, the HTTP
 * control API, the WebSocket live channel and the UDP broadcast receiver.
 * Rendering and settings live in main.c; net.c only drives them. */

void net_init(void);

/* Called around light sleep.  Stopping Wi-Fi lets the C3 power down cleanly. */
void net_suspend(void);
void net_resume(void);

const char *net_ip(void);
const char *net_name(void);
const char *net_ssid(void);
bool net_is_ap(void);
