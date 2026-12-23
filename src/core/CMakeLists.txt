# The core knows nothing about Qt: packets, checksums, the simulator, statistics.
add_library(ds_core STATIC
    backoff.h
    bytes.cpp bytes.h
    checksum.cpp checksum.h
    command.cpp command.h
    command_queue.cpp command_queue.h
    decoder.cpp decoder.h
    device_simulator.cpp device_simulator.h
    history.cpp history.h
    live_store.cpp live_store.h
    message.cpp message.h
    packet_format.cpp packet_format.h
    packet_format_loader.cpp
    port_match.cpp port_match.h
    sequence_tracker.cpp sequence_tracker.h
    session_clock.cpp session_clock.h
    stream_parser.cpp stream_parser.h
)
target_compile_features(ds_core PUBLIC cxx_std_20)
target_include_directories(ds_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
find_package(Threads REQUIRED)
target_link_libraries(ds_core PUBLIC Threads::Threads PRIVATE ds_warnings nlohmann_json::nlohmann_json)
# Places of values in the text, for "line 12, column 15" in messages.
target_compile_definitions(ds_core PRIVATE JSON_DIAGNOSTIC_POSITIONS=1)
