qt_add_executable(devicescope WIN32 main.cpp)
target_link_libraries(devicescope PRIVATE ds_gui ds_warnings)
target_compile_definitions(devicescope PRIVATE DS_VERSION="${PROJECT_VERSION}")
