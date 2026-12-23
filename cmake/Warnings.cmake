# Own code is built with strict warnings; in CI they stop the build. Third-party code is not.
add_library(ds_warnings INTERFACE)
if(MSVC)
    target_compile_options(ds_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
    target_compile_definitions(ds_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
    if(DS_WARNINGS_AS_ERRORS)
        target_compile_options(ds_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(ds_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wold-style-cast
        -Wnon-virtual-dtor -Woverloaded-virtual -Wnull-dereference)
    if(DS_WARNINGS_AS_ERRORS)
        target_compile_options(ds_warnings INTERFACE -Werror)
    endif()
endif()
