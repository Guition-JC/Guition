idf_component_register(
    SRCS
        "music_player_service.c"
        "music_player.c"
        "music_player_state.c"
        "music_sd_source.c"
        "music_sd_catalog.c"
        "music_bt_state.c"
        "music_bt_source.c"
        "music_bt_gmf.c"
        "music_bt_power_store.c"
        "music_volume_store.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        heap
        audio_runtime
        bt
        esp_audio_codec
        esp_bt_audio
        gmf_audio
        gmf_core
        gmf_io
        gmf_loader
        memory_monitor
        nvs_flash
)

# esp_bt_audio 1.1 registers codecs before Bluedroid finishes restarting the sink.
if(CONFIG_BT_A2DP_ENABLE AND (CONFIG_ESP_BOARD_JC1060F570C OR CONFIG_ESP_BOARD_JC8048F550))
    idf_component_get_property(bt_audio_dir espressif__esp_bt_audio COMPONENT_DIR)
    idf_component_get_property(bt_audio_lib espressif__esp_bt_audio COMPONENT_LIB)
    set(sink_source "${bt_audio_dir}/src/classic/profiles/bt_audio_a2dp_sink.c")
    set(patched_sink "${CMAKE_CURRENT_BINARY_DIR}/bt_audio_a2dp_sink.c")
    set(sink_patch "${CMAKE_CURRENT_LIST_DIR}/bt_audio_a2dp_sink.patch")
    find_package(Git REQUIRED)
    configure_file("${sink_source}" "${patched_sink}" COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sink_patch}")
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --no-index "${sink_patch}"
                    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
                    COMMAND_ERROR_IS_FATAL ANY)
    get_target_property(bt_audio_sources ${bt_audio_lib} SOURCES)
    list(REMOVE_ITEM bt_audio_sources "${sink_source}")
    set_property(TARGET ${bt_audio_lib} PROPERTY SOURCES ${bt_audio_sources} "${patched_sink}")
endif()
