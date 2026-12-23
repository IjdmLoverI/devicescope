find_package(Qt6 6.8 REQUIRED COMPONENTS Test)

# With GCC the macros QTRY_... of Qt 6.8 themselves give this warning.
add_library(ds_test_warnings INTERFACE)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(ds_test_warnings INTERFACE -Wno-conversion)
endif()

# One program per file: a crash in one does not hide the results of the others.
function(ds_add_test name)
    cmake_parse_arguments(ARG "" "TIMEOUT" "LIBS" ${ARGN})
    if(NOT ARG_TIMEOUT)
        set(ARG_TIMEOUT 60)
    endif()
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE Qt6::Test ds_warnings ds_test_warnings ${ARG_LIBS})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(${name} PRIVATE
        DS_FORMATS_DIR="${PROJECT_SOURCE_DIR}/formats")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        TIMEOUT ${ARG_TIMEOUT}
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
    if(WIN32)
        # The offscreen platform does not look for the fonts of Windows on its own.
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=C:/Windows/Fonts")
        get_target_property(qmake Qt6::qmake IMPORTED_LOCATION)
        cmake_path(GET qmake PARENT_PATH qt_bin)
        cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH compiler_bin)
        # The compiler goes first: Qt may bring an older copy of the C++ runtime library.
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${qt_bin}" "PATH=path_list_prepend:${compiler_bin}")
    endif()
endfunction()

ds_add_test(tst_bytes LIBS ds_core)
ds_add_test(tst_packet_format LIBS ds_core)
ds_add_test(tst_stream_parser LIBS ds_core)
ds_add_test(tst_device_simulator LIBS ds_core)
ds_add_test(tst_live LIBS ds_core)

if(DS_BUILD_APP)
    ds_add_test(tst_commands LIBS ds_engine)
    ds_add_test(tst_web LIBS ds_web Qt6::Network ds_httplib nlohmann_json::nlohmann_json TIMEOUT 120)
    ds_add_test(tst_link LIBS ds_engine TIMEOUT 120)
    ds_add_test(tst_recording LIBS ds_engine TIMEOUT 180)
    ds_add_test(tst_window LIBS ds_gui TIMEOUT 600)
    if(DS_WITH_SERIAL AND UNIX)
        target_link_libraries(tst_link PRIVATE util)
    endif()
endif()
