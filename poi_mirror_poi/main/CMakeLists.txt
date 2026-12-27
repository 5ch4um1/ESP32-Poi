idf_component_register(SRCS "main.c" "net.c" "animations.c" "palettes.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_wifi esp_netif esp_event
                                esp_http_server esp_http_client esp_adc
                                esp_driver_gpio esp_driver_spi
                                esp_timer led_strip lwip
                       EMBED_FILES "www/index.html"
                       EMBED_TXTFILES "ca_isrg_root_x1.pem")
