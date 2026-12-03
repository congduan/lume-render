cmake_minimum_required(VERSION 3.16)

# Dual-mode CMakeLists.txt:
#   1. ESP-IDF component mode (when included by an ESP-IDF project directly).
#   2. Standalone CMake project (host builds, cross-compilation, CI, examples).
if(DEFINED ESP_PLATFORM AND ESP_PLATFORM)
    set(LUME_RENDER_SRCS
        "src/lume_render.c"
        "src/lume_render_text.c"
        "src/lume_render_font.c"
        "src/lume_render_fonts.c"
        "src/lume_render_layout.c"
        "src/lume_render_hit.c"
    )
    set(LUME_RENDER_INCLUDES "include" "include/lume")
    set(LUME_RENDER_REQUIRES "")
    if(CONFIG_LUME_RENDER_ESP32_PORT)
        list(APPEND LUME_RENDER_SRCS
            "platform/platform.c"
            "platform/esp32/lume_plat_esp32.c"
        )
        list(APPEND LUME_RENDER_INCLUDES "platform" "platform/esp32")
        list(APPEND LUME_RENDER_REQUIRES driver esp_timer)
    endif()
    idf_component_register(
        SRCS ${LUME_RENDER_SRCS}
        INCLUDE_DIRS ${LUME_RENDER_INCLUDES}
        REQUIRES ${LUME_RENDER_REQUIRES}
    )
    return()
endif()

project(lume_render LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(LUME_RENDER_BUILD_TESTS "Build freestanding host test harnesses" ON)
option(LUME_RENDER_BUILD_EXAMPLES "Build host examples" ON)

# Pure algorithm core: zero OS, zero MCU, zero malloc.
add_library(lume_render STATIC
    src/lume_render.c
    src/lume_render_text.c
    src/lume_render_font.c
    src/lume_render_fonts.c
    src/lume_render_layout.c
    src/lume_render_hit.c
)
target_include_directories(lume_render PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/lume"
)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(lume_render PRIVATE -Wall -Wextra -Werror)
endif()

# Host platform port (libc monotonic clock, stderr logger, framebuffer flush, PPM).
add_library(lume_render_host STATIC
    platform/platform.c
    platform/host/lume_plat_host.c
)
target_include_directories(lume_render_host PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/platform"
    "${CMAKE_CURRENT_SOURCE_DIR}/platform/host"
)
target_link_libraries(lume_render_host PUBLIC lume_render)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(lume_render_host PRIVATE -Wall -Wextra -Werror)
endif()

if(LUME_RENDER_BUILD_TESTS)
    enable_testing()

    set(LUME_TEST_TARGETS
        lume_render
        lume_render_text
        lume_render_layout
        lume_render_hit
        lume_render_transition
        lume_damage_band
    )
    foreach(t IN LISTS LUME_TEST_TARGETS)
        add_executable("test_${t}" "tests/${t}.c")
        target_link_libraries("test_${t}" PRIVATE lume_render)
        if(UNIX)
            target_link_libraries("test_${t}" PRIVATE m)
        endif()
        if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options("test_${t}" PRIVATE -Wall -Wextra -Werror)
        endif()
        add_test(NAME "${t}" COMMAND "test_${t}")
    endforeach()

    add_executable(test_lume_platform tests/lume_platform_test.c)
    target_link_libraries(test_lume_platform PRIVATE lume_render_host)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_lume_platform PRIVATE -Wall -Wextra -Werror)
    endif()
    add_test(NAME lume_platform COMMAND test_lume_platform)
endif()

if(LUME_RENDER_BUILD_EXAMPLES)
    add_executable(hello_ppm examples/hello_ppm.c)
    target_link_libraries(hello_ppm PRIVATE lume_render_host)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(hello_ppm PRIVATE -Wall -Wextra -Werror)
    endif()
endif()
