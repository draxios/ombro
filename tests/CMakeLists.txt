# Ombro engine tests — builds natively on any platform (no Windows APIs).
#   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
cmake_minimum_required(VERSION 3.20)
project(ombro_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)   # the long simulations are slow unoptimized
endif()

set(OMBRO_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../src)

add_executable(engine_tests
    engine_tests.cpp
    ${OMBRO_SRC}/visualization.cpp
    ${OMBRO_SRC}/overlay.cpp
)
target_include_directories(engine_tests PRIVATE ${OMBRO_SRC})

if(MSVC)
    target_compile_options(engine_tests PRIVATE /W4 /utf-8)
else()
    target_compile_options(engine_tests PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_test(NAME engine_tests COMMAND engine_tests)
