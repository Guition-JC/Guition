if(CMAKE_BUILD_EARLY_EXPANSION)
    return()
endif()

# Each desktop app declares its descriptor in its own module. Emit references so
# all descriptors are linked even when the main component is a static library.
file(GLOB_RECURSE DESKTOP_APP_SRCS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/*_desktop_app.c")
set(_desktop_app_externs "")
set(_desktop_app_entries "")
set(_desktop_app_names "")
foreach(_desktop_app_source IN LISTS DESKTOP_APP_SRCS)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_desktop_app_source}")
    file(STRINGS "${_desktop_app_source}" _desktop_app_declarations
        REGEX "^DESKTOP_APP_REGISTER\\([A-Za-z0-9_]+\\)")
    foreach(_desktop_app_declaration IN LISTS _desktop_app_declarations)
        string(REGEX REPLACE "^DESKTOP_APP_REGISTER\\(([A-Za-z0-9_]+)\\).*" "\\1"
            _desktop_app_name "${_desktop_app_declaration}")
        if(_desktop_app_name IN_LIST _desktop_app_names)
            message(FATAL_ERROR "Duplicate desktop app descriptor: ${_desktop_app_name}")
        endif()
        list(APPEND _desktop_app_names "${_desktop_app_name}")
        string(APPEND _desktop_app_externs "extern const desktop_app_t desktop_app_${_desktop_app_name};\n")
        string(APPEND _desktop_app_entries "    &desktop_app_${_desktop_app_name},\n")
    endforeach()
endforeach()

set(_desktop_app_registry "${CMAKE_CURRENT_BINARY_DIR}/desktop_app_registry.c")
file(GENERATE OUTPUT "${_desktop_app_registry}" CONTENT
    "#include \"desktop_app.h\"\n\n${_desktop_app_externs}\nconst desktop_app_t *const desktop_registered_apps[] = {\n${_desktop_app_entries}};\nconst size_t desktop_registered_app_count = sizeof(desktop_registered_apps) / sizeof(desktop_registered_apps[0]);\n")
list(APPEND DESKTOP_APP_SRCS "${_desktop_app_registry}")
