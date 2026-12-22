# The core knows nothing about Qt: packets, checksums, the simulator, statistics.
add_library(ds_core STATIC
    bytes.cpp bytes.h
    checksum.cpp checksum.h
    device_simulator.cpp device_simulator.h
    message.cpp message.h
    packet_format.cpp packet_format.h
    packet_format_loader.cpp
    sequence_tracker.cpp sequence_tracker.h
    stream_parser.cpp stream_parser.h
)
target_compile_features(ds_core PUBLIC cxx_std_20)
target_include_directories(ds_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(ds_core PRIVATE ds_warnings nlohmann_json::nlohmann_json)
# Places of values in the text, for "line 12, column 15" in messages.
target_compile_definitions(ds_core PRIVATE JSON_DIAGNOSTIC_POSITIONS=1)
