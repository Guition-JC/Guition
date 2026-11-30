idf_component_register(
    SRCS "pcmonitor_web.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_REQUIRES espressif__cjson esp_hw_support esp_timer freertos i18n lwip pcmonitor
    EMBED_FILES "pcmonitor.html"
)
