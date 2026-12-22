add_library(ds_gui STATIC
    connection_dialog.cpp connection_dialog.h
    elided_label.cpp elided_label.h
    graph_widget.cpp graph_widget.h
    main_window.cpp main_window.h
    send_page.cpp send_page.h
    sessions_page.cpp sessions_page.h
    tables.cpp tables.h
    text.cpp text.h
    theme.cpp theme.h
    web_page_tab.cpp web_page_tab.h
)
target_link_libraries(ds_gui PUBLIC ds_engine ds_web Qt6::Widgets PRIVATE ds_warnings)
qt_add_resources(ds_gui formats
    PREFIX /formats
    BASE ${PROJECT_SOURCE_DIR}/formats
    FILES
        ${PROJECT_SOURCE_DIR}/formats/weather-station.json
        ${PROJECT_SOURCE_DIR}/formats/motion-sensor.json
        ${PROJECT_SOURCE_DIR}/formats/water-tank.json)

qt_add_resources(ds_gui icons PREFIX /icons BASE icons FILES
    icons/check.png icons/devicescope.png)

if(DS_WITH_TRANSLATIONS)
    find_package(Qt6 6.8 REQUIRED COMPONENTS LinguistTools)
    # The target update_translations collects new texts into the .ts files.
    qt_add_translations(ds_gui
        TS_FILES ${PROJECT_SOURCE_DIR}/i18n/devicescope_uk.ts
        PLURALS_TS_FILE ${PROJECT_SOURCE_DIR}/i18n/devicescope_en.ts
        SOURCE_TARGETS ds_core ds_engine ds_web ds_gui
        LUPDATE_OPTIONS -locations none -no-obsolete
        RESOURCE_PREFIX /i18n)
endif()
