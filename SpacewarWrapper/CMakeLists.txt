cmake_minimum_required(VERSION 3.16)
project(SpacewarWrapper)

set(CMAKE_CXX_STANDARD 17)

# For 64-bit build
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(OUTPUT_NAME "steam_api64")
else()
    set(OUTPUT_NAME "steam_api")
endif()

# Include MinHook
include_directories(include)

# Create DLL
add_library(${PROJECT_NAME} SHARED
    wrapper.cpp
    achievement_notify.cpp
    lib/buffer.c
    lib/hook.c
    lib/trampoline.c
    lib/hde/hde32.c
    lib/hde/hde64.c
)

# Output name
set_target_properties(${PROJECT_NAME} PROPERTIES
    OUTPUT_NAME ${OUTPUT_NAME}
    PREFIX ""
)

# For MinGW, use different approach for exports
if(MINGW)
    # MinGW uses different syntax - exports defined in source with __declspec(dllexport)
    # We need to generate exports from .def manually or use --output-def
    target_link_options(${PROJECT_NAME} PRIVATE 
        "-Wl,--output-def,${CMAKE_BINARY_DIR}/steam_api64.def"
        "-Wl,--enable-stdcall-fixup"
        "-static-libgcc"
        "-static-libstdc++"
        "-static"
        "-lpthread"
    )
else()
    # MSVC uses .def file directly
    set_target_properties(${PROJECT_NAME} PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/steam_api64.def"
    )
endif()

# Link Windows libraries
target_link_libraries(${PROJECT_NAME} advapi32 shell32 winmm shlwapi)
