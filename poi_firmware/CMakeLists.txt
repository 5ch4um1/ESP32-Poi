cmake_minimum_required(VERSION 3.16)
set(PARTITION_TABLE_CSV "${CMAKE_CURRENT_SOURCE_DIR}/partitions.csv")
set(COMPONENTS
    main
    nimble
    led_strip
    nvs_flash
    esp_littlefs
    fatfs
    esp_adc
    esp_driver_gpio
    esp_driver_spi
    esp_hw_support
    esp_system
    freertos
    log
    heap
    soc
    hal
    esp_rom
    esp_common
    esp_ringbuf
    vfs
    newlib
)
# --- LED hardware variants (see webflasher) ---
#   idf.py build                                  -> 20x WS2812 (default)
#   idf.py -B build_25ws build -DLED_COUNT=25      -> 25x WS2812
#   idf.py -B build_55apa build -DLED_COUNT=55 -DLED_APA102=1 -> 55x APA102
set(LED_COUNT 20 CACHE STRING "Number of LEDs on the strip")
set(LED_APA102 0 CACHE STRING "1 = APA102/SK9822 (SPI), 0 = WS2812 (RMT)")
add_compile_definitions(LED_COUNT=${LED_COUNT} LED_TYPE_APA102=${LED_APA102})

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(openpixelpoi-streaming)
