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
