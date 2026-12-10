if(CONFIG_ESP_BOARD_JC8048F550 OR CONFIG_ESP_BOARD_JC8048F543)
    set(DESKTOP_ICON_RESOLUTION 800x480)
else()
    set(DESKTOP_ICON_RESOLUTION 1024x600)
endif()

set(DESKTOP_ICON_NAMES
    image_serial image_video img_aichat img_calculator img_clock
    img_ethernet img_gpio img_i2ctools img_music img_pcmonitor img_picture img_setting
    img_spectrum img_test img_touch img_usbstick img_wifi)
set(BUILTIN_ASSET_DIR "asset/${DESKTOP_ICON_RESOLUTION}")
set(TECH_ASSET_DIR "asset/theme-tech/${DESKTOP_ICON_RESOLUTION}")

set(MUSIC_ARTWORK_SRCS
    "${BUILTIN_ASSET_DIR}/img_album.c"
    "${BUILTIN_ASSET_DIR}/img_disc.c"
    "${BUILTIN_ASSET_DIR}/img_tonearm.c"
    "asset/theme-tech/music.c")
if(CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED)
    set(DESKTOP_ICON_SRCS "asset/theme-tech/icons.c")
    foreach(icon IN LISTS DESKTOP_ICON_NAMES)
        list(APPEND DESKTOP_ICON_SRCS "${BUILTIN_ASSET_DIR}/${icon}.c")
    endforeach()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/ui/desktop_apps.cmake")

idf_component_register(
    SRCS
        ${DESKTOP_APP_SRCS}
        ${DESKTOP_ICON_SRCS}
        ${MUSIC_ARTWORK_SRCS}
        "app/FactoryDemo.c"
        "ui/spectrum/spectrum_app.c"
        "ui/aichat/aichat_view.c"
        "ui/desktop_ui.c"
        "ui/desktop_theme.c"
        "ui/desktop_fullscreen_layout.c"
        "ui/desktop_big_buffer.c"
        "ui/desktop_exit_gesture.c"
        "ui/touch/app_touch_view.c"
        "ui/desktop_wallpaper.c"
        "ui/photo/app_photo_view.c"
        "ui/photo/media_catalog_loader.c"
        "ui/music/app_music_anim.c"
        "ui/music/app_music_view.c"
        "ui/video/app_video_player_view.c"
        "ui/video/desktop_boot_video.c"
        "ui/desktop_font.c"
        "ui/weather/desktop_weather_bar.c"
        "ui/wifi/app_wifi_view.c"
        "ui/wifi/app_wifi_connection_view.c"
        "ui/wifi/app_wifi_provisioning_view.c"
        "ui/wifi/app_wifi_widgets.c"
        "ui/ethernet/app_ethernet_view.c"
        "ui/gpio/app_gpio_view.c"
        "web/settings_server.c"
        "web/standby_web.c"
        "ui/serial/app_serial_ui.c"
        "ui/clock/app_clock_view.c"
        "ui/clock/app_clock_assets.c"
        "ui/clock/app_clock_catalog.c"
        "ui/clock/app_clock_analog.c"
        "ui/clock/app_clock_face.c"
        "ui/clock/app_clock_flip.c"
        "ui/clock/app_clock_prefs.c"
        "ui/clock/app_clock_seven.c"
        "ui/settings/app_settings_view.c"
        "ui/settings/battery_display_prefs.c"
        "ui/factorytest/app_factory_test_view.c"
        "ui/factorytest/app_ft_touch_view.c"
        "ui/usb_stick_app.c"
        "ui/i2ctools_app.c"
        "ui/i2ctools_app_ops.c"
        "ui/i2ctools_view.c"
        "ui/i2ctools_view_layout.c"
        "ui/i2ctools_view_input.c"
        "ui/i2ctools_view_widgets.c"
        "ui/power/desktop_seven_segment.c"
        "ui/power/desktop_sleep_view.c"
    INCLUDE_DIRS
        "."
        "app"
        "ui/aichat"
        "ui"
        "ui/touch"
        "ui/photo"
        "ui/music"
        "ui/video"
        "ui/wifi"
        "ui/ethernet"
        "ui/gpio"
        "web"
        "ui/weather"
        "ui/clock"
        "ui/settings"
        "ui/factorytest"
        "ui/serial"
        "ui/power"
    EMBED_TXTFILES "web/settings.html" "web/settings_default.css" "web/settings_tech.css"
)

# The F550 software renderer and widget layout share the LVGL task.
if(CONFIG_ESP_BOARD_JC8048F550 AND CONFIG_COMPILER_OPTIMIZATION_DEBUG)
    idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
    target_compile_options(${lvgl_lib} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-O2>")
endif()

target_add_binary_data(${COMPONENT_LIB} "${TECH_ASSET_DIR}/tech_music_artwork.bin" BINARY ALIGN 4)
if(CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED)
    target_add_binary_data(${COMPONENT_LIB} "${TECH_ASSET_DIR}/tech_desktop_icons.bin" BINARY ALIGN 4)
endif()

set(ASSETS_SPIFFS_DIR "${CMAKE_CURRENT_LIST_DIR}/../spiffs/${DESKTOP_ICON_RESOLUTION}")
if(NOT (CONFIG_ESP_BOARD_JC1060F570C OR CONFIG_ESP_BOARD_JC8048F550 OR CONFIG_ESP_BOARD_JC8048F543))
    message(WARNING
        "No board selected yet; defaulting SPIFFS assets to 1024x600. "
        "Run `idf.py bmgr -b jc1060f570c` to select the board.")
endif()

# SPIFFS paths include a leading slash and must fit CONFIG_SPIFFS_OBJ_NAME_LEN.
set(ASSETS_STAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/assets")
set(ASSETS_STAGE_COMMANDS
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${ASSETS_STAGE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${ASSETS_SPIFFS_DIR}" "${ASSETS_STAGE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy
        "${CMAKE_CURRENT_LIST_DIR}/${TECH_ASSET_DIR}/wallpaper.jpg"
        "${ASSETS_STAGE_DIR}/image/wallpaper-tech.jpg")

# Keep the F550 player's first frame independent of SPIFFS file lookups.
if(CONFIG_ESP_BOARD_JC8048F550)
    set(music_controls icon_c icon_vol icon_vol_p icon_prev icon_prev_p icon_play
                       icon_pause icon_next icon_next_p icon_bt icon_bt_p)
    set(video_controls play pause prev next volume)
    foreach(player IN ITEMS music video)
        set(control_icons "")
        foreach(icon IN LISTS ${player}_controls)
            set(png "${ASSETS_SPIFFS_DIR}/icon/${player}/${icon}.png")
            target_add_binary_data(${COMPONENT_LIB} "${png}" BINARY)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${png}")
            file(SIZE "${png}" png_size)
            string(APPEND control_icons "EMBEDDED_IMAGE(${player}_${icon}, ${icon}_png, ${png_size})\n")
        endforeach()
        if(player STREQUAL "music" AND CONFIG_SPIRAM_RODATA)
            # The gallery also uses this JPEG, so keep its SPIFFS copy.
            set(backdrop "${ASSETS_SPIFFS_DIR}/image/4.jpg")
            target_add_binary_data(${COMPONENT_LIB} "${backdrop}" BINARY RENAME_TO music_background_jpg ALIGN 64)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${backdrop}")
            file(SIZE "${backdrop}" backdrop_size)
            string(APPEND control_icons "EMBEDDED_IMAGE(music_background_image, music_background_jpg, ${backdrop_size})\n")
        endif()
        configure_file("ui/control_icons.h.in" "${player}_control_icons.h" @ONLY)
        list(APPEND ASSETS_STAGE_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${ASSETS_STAGE_DIR}/icon/${player}")
    endforeach()
    if(CONFIG_SPIRAM_RODATA)
        set(backdrop "${ASSETS_SPIFFS_DIR}/clock/clock_background.jpg")
        target_add_binary_data(${COMPONENT_LIB} "${backdrop}" BINARY ALIGN 64)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${backdrop}")
        file(SIZE "${backdrop}" backdrop_size)
        set(control_icons "EMBEDDED_IMAGE(clock_background, clock_background_jpg, ${backdrop_size})")
        configure_file("ui/control_icons.h.in" "clock_background.h" @ONLY)
        list(APPEND ASSETS_STAGE_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E rm -f "${ASSETS_STAGE_DIR}/clock/clock_background.jpg")

        # Both JPEGs are also selectable in the gallery under their SPIFFS paths.
        set(classic_wallpaper "${ASSETS_SPIFFS_DIR}/image/2.jpg")
        set(tech_wallpaper "${CMAKE_CURRENT_LIST_DIR}/${TECH_ASSET_DIR}/wallpaper.jpg")
        set(control_icons "")
        foreach(wallpaper IN ITEMS classic_wallpaper tech_wallpaper)
            set(jpeg "${${wallpaper}}")
            target_add_binary_data(${COMPONENT_LIB} "${jpeg}" BINARY RENAME_TO ${wallpaper}_jpg ALIGN 64)
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${jpeg}")
            file(SIZE "${jpeg}" jpeg_size)
            string(APPEND control_icons "EMBEDDED_IMAGE(${wallpaper}, ${wallpaper}_jpg, ${jpeg_size})\n")
        endforeach()
        configure_file("ui/control_icons.h.in" "desktop_wallpapers.h" @ONLY)
    endif()
endif()

if(NOT CONFIG_FACTORY_DESKTOP_ICONS_EMBEDDED)
    list(APPEND ASSETS_STAGE_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_CURRENT_LIST_DIR}/${BUILTIN_ASSET_DIR}/img_pcmonitor.png"
            "${ASSETS_STAGE_DIR}/icon/img_pcmonitor.png"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_LIST_DIR}/${TECH_ASSET_DIR}/icon" "${ASSETS_STAGE_DIR}/ticon")
    if(EXISTS "${ASSETS_SPIFFS_DIR}/icon/img_calculator.png.png"
            AND NOT EXISTS "${ASSETS_SPIFFS_DIR}/icon/img_calculator.png")
        list(APPEND ASSETS_STAGE_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E rename "${ASSETS_STAGE_DIR}/icon/img_calculator.png.png"
                "${ASSETS_STAGE_DIR}/icon/img_calculator.png")
    endif()
endif()

add_custom_target(stage_desktop_assets ${ASSETS_STAGE_COMMANDS} VERBATIM)
spiffs_create_partition_image(assets "${ASSETS_STAGE_DIR}"
    FLASH_IN_PROJECT DEPENDS stage_desktop_assets)

# The bundled font is packed into its own partition (see partitions.csv) and
# memory-mapped at runtime: FreeType then reads glyphs straight out of the mapped
# image instead of streaming them through a file system. The generated header
# goes to the build directory, and the font's C identifier-safe file name keeps
# the generated enum valid.
spiffs_create_partition_assets(fonts ${CMAKE_CURRENT_LIST_DIR}/../fonts/embedded
    FLASH_IN_PROJECT
    MMAP_FILE_SUPPORT_FORMAT ".ttf"
    IMPORT_INC_PATH "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
# The header is generated by the assets target, so main must wait for it.
add_dependencies(${COMPONENT_LIB} assets_fonts_bin)

# esp_bt_audio's GMF I/O source includes gmf_core headers, but the installed
# component manifest does not expose that include path to its own target.
if(CONFIG_ESP_BT_AUDIO_GMF_IO_SUPPORT)
    idf_component_get_property(ESP_BT_AUDIO_COMPONENT_LIB espressif__esp_bt_audio COMPONENT_LIB)
    idf_component_get_property(GMF_CORE_COMPONENT_DIR espressif__gmf_core COMPONENT_DIR)
    target_include_directories(${ESP_BT_AUDIO_COMPONENT_LIB} PRIVATE
                               "${GMF_CORE_COMPONENT_DIR}/include")
endif()
