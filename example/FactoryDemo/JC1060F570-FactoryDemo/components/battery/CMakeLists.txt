idf_component_register(
    SRCS "battery_service.c" "battery_trend.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES display espressif__adc_battery_estimation esp_adc esp_timer nvs_flash usb_storage
)

if(CONFIG_IDF_TARGET_ESP32S31)
    idf_component_get_property(estimator_lib espressif__adc_battery_estimation COMPONENT_LIB)
    target_compile_options(${estimator_lib} PRIVATE
        "-include" "${CMAKE_CURRENT_LIST_DIR}/adc_calibration_s31.h")
endif()
