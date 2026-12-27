cmake_minimum_required(VERSION 3.16)

# --- LED hardware variants (see webflasher) ---
#   idf.py build                                          -> 20x WS2812 (default)
#   idf.py -B build_25ws build -DLED_COUNT=25             -> 25x WS2812
#   idf.py -B build_55apa build -DLED_COUNT=55 -DLED_APA102=1 -> 55x APA102
set(LED_COUNT 20 CACHE STRING "Number of LEDs on the strip")
set(LED_APA102 0 CACHE STRING "1 = APA102/SK9822 (SPI), 0 = WS2812 (RMT)")
add_compile_definitions(LED_COUNT=${LED_COUNT} LED_TYPE_APA102=${LED_APA102})

# --- Private Wi-Fi build (optional) ---
# The repository default in main/net.c is the placeholder network
# ("wifi-network-name"/"wifi-password"). For a private build, override it
# on the build line so real credentials never end up in the repo:
#   idf.py build -DPOI_WIFI_SSID=\"YourNetwork\" -DPOI_WIFI_PASS=\"YourPass\"
set(POI_WIFI_SSID "" CACHE STRING "Override compiled-in Wi-Fi SSID (private builds)")
set(POI_WIFI_PASS "" CACHE STRING "Override compiled-in Wi-Fi password (private builds)")
if(POI_WIFI_SSID)
    add_compile_definitions(POI_WIFI_SSID=\"${POI_WIFI_SSID}\")
endif()
if(POI_WIFI_PASS)
    add_compile_definitions(POI_WIFI_PASS=\"${POI_WIFI_PASS}\")
endif()

# --- Wi-Fi setup-first mode (used for the webflasher builds) ---
# 1 = a fresh poi (nothing saved in NVS) opens its setup access point
# (PoiSetup-XXXX, http://192.168.4.1/) immediately on boot, so the owner
# configures Wi-Fi once from the control page right after flashing.
# The webflasher builds ship with the placeholder credentials and this set
# to 1; the repo default stays 0 (hard-coded Wi-Fi first, setup AP as
# fallback via POI_WIFI_SETUP_AP).
set(POI_WIFI_AP_FIRST 0 CACHE STRING "1 = start the setup AP first on fresh boot")
add_compile_definitions(POI_WIFI_AP_FIRST=${POI_WIFI_AP_FIRST})

# --- Discovery beacon (optional) ---
# 1 = while connected to a Wi-Fi network the poi announces itself to the
# discovery server (https://5ch4um1.es/api/poi-discover, TLS) so the hosted
# control app's "Scan" button can find it. The server keys one file per
# network by a hash of the request's source IP — only devices behind the
# same router ever see a poi, there is no global list. The announcement is
# authenticated with POI_DISCOVER_TOKEN (empty = beacon disabled).
# POI_BEACON=0 disables the feature entirely.
set(POI_BEACON 1 CACHE STRING "1 = send discovery beacons while connected")
add_compile_definitions(POI_BEACON=${POI_BEACON})

set(POI_DISCOVER_TOKEN "" CACHE STRING "Discovery beacon token (private builds)")
if(POI_DISCOVER_TOKEN)
    add_compile_definitions(POI_DISCOVER_TOKEN=\"${POI_DISCOVER_TOKEN}\")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(poi-mirror-poi)
