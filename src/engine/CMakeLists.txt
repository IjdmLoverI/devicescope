# Everything that talks to devices, disks and the network, still without a window.
add_library(ds_engine STATIC
    database.cpp database.h
    engine.cpp engine.h
    exporter.cpp exporter.h
    link.cpp link.h
    network_sources.cpp network_sources.h
    recorder.cpp recorder.h
    replay_source.cpp replay_source.h
    simulator_source.cpp simulator_source.h
    source.cpp source.h
    source_settings.cpp source_settings.h
)
target_link_libraries(ds_engine
    PUBLIC ds_core Qt6::Core Qt6::Network Qt6::Sql
    PRIVATE ds_warnings ds_xlsxwriter)
if(DS_WITH_SERIAL)
    target_sources(ds_engine PRIVATE serial_source.cpp serial_source.h)
    target_link_libraries(ds_engine PUBLIC Qt6::SerialPort)
    target_compile_definitions(ds_engine PUBLIC DS_WITH_SERIAL)
endif()
