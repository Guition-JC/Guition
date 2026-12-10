idf_component_register(SRCS "app_main.c" "test_display.c" "test_audio.c" "test_storage.c" "test_model.c" "test_accessories.c"
                       INCLUDE_DIRS ".")
if(CONFIG_GUITION_TEST_LANGUAGE_CHINESE)
    target_sources(${COMPONENT_LIB} PRIVATE "test_font.c")
endif()
idf_build_set_property(COMPILE_DEFINITIONS "LV_COLOR_FORMAT_DEFAULT=LV_COLOR_FORMAT_RGB565;LV_COLOR_DEPTH=16" APPEND)
