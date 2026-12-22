# The page is compiled into the program, so there is nothing to install or to lose.
foreach(kind html css js)
    set(source ${CMAKE_CURRENT_SOURCE_DIR}/page/page.${kind})
    file(READ ${source} page_${kind})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${source})
endforeach()
configure_file(web_page.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/web_page.cpp @ONLY)

add_library(ds_web STATIC
    web_page.h ${CMAKE_CURRENT_BINARY_DIR}/web_page.cpp
    web_server.cpp web_server.h)
target_link_libraries(ds_web
    PUBLIC ds_core
    PRIVATE ds_warnings nlohmann_json::nlohmann_json ds_httplib)
