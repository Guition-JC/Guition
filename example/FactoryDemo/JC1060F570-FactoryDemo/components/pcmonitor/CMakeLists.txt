idf_component_register(
    SRCS "monitor_collector.c" "monitor_json.c" "monitor_graphics.c"
         "monitor_samples.c" "monitor_ui.c" "monitor_standby.c" "pcmonitor_service.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl
    PRIV_REQUIRES esp_http_client esp_timer freertos mbedtls nvs_flash esp_netif)
