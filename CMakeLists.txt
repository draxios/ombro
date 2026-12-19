cmake_minimum_required(VERSION 3.20)
project(ombro LANGUAGES CXX RC)

# Windows-only project (Win32 DLL, Direct3D 11)
if(NOT WIN32)
    message(FATAL_ERROR "Ombro requires Windows (Win32 DLL + Direct3D 11)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Link the C/C++ runtime statically. A plugin DLL must not depend on the
# user having the matching Visual C++ Redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(vis_ombro SHARED
    src/plugin.cpp
    src/renderer.cpp
    src/visualization.cpp
    src/overlay.cpp
    src/config.cpp
    src/ombro.rc
    ombro.def
)

target_include_directories(vis_ombro PRIVATE src)

if(MSVC)
    target_compile_options(vis_ombro PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:
            /W4         # High warning level
            /sdl        # Security Development Lifecycle checks
            /guard:cf   # Control Flow Guard (compile side)
            /utf-8      # Sources are UTF-8 (em-dashes in comments/wide strings)
            /permissive-
            /MP         # Parallel compilation
            /wd4100     # Unreferenced formal parameter (common in callbacks)
        >
    )
    target_link_options(vis_ombro PRIVATE
        /GUARD:CF       # Control Flow Guard (link side; required for CFG to take effect)
        /DYNAMICBASE
        /NXCOMPAT
    )
elseif(MINGW)
    target_compile_options(vis_ombro PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas>
    )
    # Same reasoning as the static MSVC runtime: no libstdc++/libgcc DLLs to ship
    target_link_options(vis_ombro PRIVATE -static -static-libgcc -static-libstdc++)
endif()

target_link_libraries(vis_ombro PRIVATE
    d3d11
    dxgi
    d3dcompiler
    user32
    gdi32
)

# Separate output directories per architecture to avoid x86/x64 collisions
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(OMBRO_ARCH "x64")
else()
    set(OMBRO_ARCH "x86")
endif()

set_target_properties(vis_ombro PROPERTIES
    OUTPUT_NAME "vis_ombro"
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/${OMBRO_ARCH}"
)

# Per-configuration output directories
foreach(CONFIG DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(vis_ombro PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${CONFIG} "${CMAKE_BINARY_DIR}/bin/${OMBRO_ARCH}"
    )
endforeach()
