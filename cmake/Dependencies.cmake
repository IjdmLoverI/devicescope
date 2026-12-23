# Every library is pinned by version and SHA-256 and is built from source. All licences are
# permissive; see THIRD_PARTY.md.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    DOWNLOAD_NO_PROGRESS ON
    SYSTEM
    EXCLUDE_FROM_ALL)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(json)

if(NOT DS_BUILD_APP)
    return()
endif()

# zlib and libxlsxwriter are only downloaded; we build the few files we need ourselves. This
# leaves out the optional parts of libxlsxwriter that are under other licences.
FetchContent_Declare(zlib
    URL https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz
    URL_HASH SHA256=02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
    DOWNLOAD_NO_PROGRESS ON
    SOURCE_SUBDIR not-used)
FetchContent_Declare(xlsxwriter
    URL https://github.com/jmcnamara/libxlsxwriter/archive/refs/tags/v1.2.5.tar.gz
    URL_HASH SHA256=41b7d307d7b579dada6a007b97b0b74d2e3068e1cf3f8b4a7774421873477215
    DOWNLOAD_NO_PROGRESS ON
    SOURCE_SUBDIR not-used)
FetchContent_Declare(httplib
    URL https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.72.0.tar.gz
    URL_HASH SHA256=9de44ef21c61ed0ab09d2f3d3ee31fb3d51b7c2926c6da4623f409df8ba2f510
    DOWNLOAD_NO_PROGRESS ON
    SOURCE_SUBDIR not-used)
FetchContent_MakeAvailable(zlib xlsxwriter httplib)

add_library(ds_httplib INTERFACE)
target_include_directories(ds_httplib SYSTEM INTERFACE ${httplib_SOURCE_DIR})
# The longest wait for the goodbye of a viewer when the server stops; the default is five seconds.
target_compile_definitions(ds_httplib INTERFACE CPPHTTPLIB_WEBSOCKET_CLOSE_TIMEOUT_SECOND=1)
if(WIN32)
    # The library needs Windows 10; some compilers offer the interfaces of an older one.
    target_compile_definitions(ds_httplib INTERFACE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
endif()
if(WIN32)
    target_link_libraries(ds_httplib INTERFACE ws2_32)
endif()

file(GLOB zlib_sources ${zlib_SOURCE_DIR}/*.c)
file(GLOB xlsxwriter_sources ${xlsxwriter_SOURCE_DIR}/src/*.c)
set(minizip_dir ${xlsxwriter_SOURCE_DIR}/third_party/minizip)
set(minizip_sources ${minizip_dir}/ioapi.c ${minizip_dir}/zip.c)
if(WIN32)
    list(APPEND minizip_sources ${minizip_dir}/iowin32.c)
endif()
# The "dtoa" part writes numbers with a point in any locale; sprintf() would write a comma in some.
add_library(ds_xlsxwriter STATIC ${zlib_sources} ${xlsxwriter_sources} ${minizip_sources}
    ${xlsxwriter_SOURCE_DIR}/third_party/dtoa/emyg_dtoa.c
    ${PROJECT_SOURCE_DIR}/src/engine/xlsx_checked_rewind.c)
target_include_directories(ds_xlsxwriter SYSTEM
    PUBLIC ${xlsxwriter_SOURCE_DIR}/include
    PRIVATE ${zlib_SOURCE_DIR})
target_compile_definitions(ds_xlsxwriter PRIVATE
    USE_STANDARD_TMPFILE USE_NO_MD5 USE_DTOA_LIBRARY)
if(MSVC)
    target_compile_definitions(ds_xlsxwriter PRIVATE
        _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
    target_compile_options(ds_xlsxwriter PRIVATE /w)
else()
    target_compile_definitions(ds_xlsxwriter PRIVATE HAVE_UNISTD_H)
    target_compile_options(ds_xlsxwriter PRIVATE -w)
endif()
# These two files read the temporary files back; the header makes them notice a full disk.
set(rewind_header ${PROJECT_SOURCE_DIR}/src/engine/xlsx_checked_rewind.h)
if(MSVC)
    set(rewind_options /DDS_REPLACE_REWIND "/FI${rewind_header}")
else()
    set(rewind_options -DDS_REPLACE_REWIND -include ${rewind_header})
endif()
set_source_files_properties(${xlsxwriter_SOURCE_DIR}/src/worksheet.c
    PROPERTIES COMPILE_OPTIONS "${rewind_options}")
if(MINGW)
    # libxlsxwriter opens files by a UTF-16 name only with MSVC. Without this a folder with
    # Ukrainian letters does not work in local MinGW builds.
    list(APPEND rewind_options -U__MINGW32__)
endif()
set_source_files_properties(${xlsxwriter_SOURCE_DIR}/src/packager.c
    PROPERTIES COMPILE_OPTIONS "${rewind_options}")
