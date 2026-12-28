# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Genitop (高通字库)
#
# GT-NanoType: Deterministic Zero-Malloc TTF & OTF/CFF Embedded Vector Font Engine
# Supports: ESP-IDF Component, Embedded Cross-Compile (ARM GCC / Clang / IAR), and Host CI.

if(ESP_PLATFORM)
    idf_component_register(
        SRCS
            "src/gt_nanotype_core.c"
            "src/gt_nanotype_glyf.c"
            "src/gt_nanotype_cff.c"
            "src/gt_nanotype_raster.c"
            "adapters/lvgl/lv_gt_nanotype.c"
        INCLUDE_DIRS
            "include"
            "adapters/lvgl"
        PRIV_INCLUDE_DIRS
            "src"
    )
    return()
endif()

cmake_minimum_required(VERSION 3.13)
project(gt_nanotype VERSION 0.2.0 LANGUAGES C)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(GT_NANOTYPE_IS_TOPLEVEL ON)
else()
    set(GT_NANOTYPE_IS_TOPLEVEL OFF)
endif()

option(GT_NANOTYPE_BUILD_SHARED     "Build gt_nanotype as a shared library (.dll/.so)" OFF)
option(GT_NANOTYPE_WITH_LVGL        "Include zero-malloc LVGL lv_font_t drop-in adapter" ON)
option(GT_NANOTYPE_DISABLE_CFF      "Pure-TTF build: strip OpenType CFF/CID parser (~11.85-12.92 KiB ARM Flash)" OFF)
option(GT_NANOTYPE_DISABLE_GLYF     "Pure-OTF build: strip TrueType glyf parser" OFF)
option(GT_NANOTYPE_XIP_ONLY         "XIP-only build: strip 128B SPI page cache & unlock 2KB pure-TTF workspace" OFF)
option(GT_NANOTYPE_BUILD_TESTS      "Build GT-NanoType pure C99 unit & I/O test suite" ${GT_NANOTYPE_IS_TOPLEVEL})
option(GT_NANOTYPE_BUILD_BENCHMARKS "Build MCU board benchmark harness host self-test" ${GT_NANOTYPE_IS_TOPLEVEL})
option(GT_NANOTYPE_BUILD_EXAMPLES   "Build dual-engine 1-line switch POC example" ${GT_NANOTYPE_IS_TOPLEVEL})

set(GT_NANOTYPE_SOURCES
    src/gt_nanotype_core.c
    src/gt_nanotype_glyf.c
    src/gt_nanotype_cff.c
    src/gt_nanotype_raster.c
)

if(GT_NANOTYPE_WITH_LVGL)
    list(APPEND GT_NANOTYPE_SOURCES adapters/lvgl/lv_gt_nanotype.c)
endif()

if(GT_NANOTYPE_BUILD_SHARED)
    add_library(gt_nanotype SHARED ${GT_NANOTYPE_SOURCES})
    if(WIN32)
        target_compile_definitions(gt_nanotype
            PRIVATE GT_NANO_BUILD_DLL
            INTERFACE GT_NANO_USE_DLL
        )
    endif()
else()
    add_library(gt_nanotype STATIC ${GT_NANOTYPE_SOURCES})
endif()

add_library(gt_nanotype::gt_nanotype ALIAS gt_nanotype)

if(GT_NANOTYPE_DISABLE_CFF)
    target_compile_definitions(gt_nanotype PUBLIC GT_NANO_DISABLE_CFF)
endif()
if(GT_NANOTYPE_DISABLE_GLYF)
    target_compile_definitions(gt_nanotype PUBLIC GT_NANO_DISABLE_GLYF)
endif()
if(GT_NANOTYPE_XIP_ONLY)
    target_compile_definitions(gt_nanotype PUBLIC GT_NANO_XIP_ONLY)
endif()

set_target_properties(gt_nanotype PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED YES
    C_EXTENSIONS OFF
)

target_include_directories(gt_nanotype
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(GT_NANOTYPE_WITH_LVGL)
    target_include_directories(gt_nanotype
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/adapters/lvgl>
            $<INSTALL_INTERFACE:include>
    )
endif()

if(MSVC)
    target_compile_options(gt_nanotype PRIVATE /utf-8 /W4)
else()
    target_compile_options(gt_nanotype PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(GT_NANOTYPE_BUILD_TESTS)
    enable_testing()
    add_executable(test_gt_nanotype tests/test_gt_nanotype.c)
    target_link_libraries(test_gt_nanotype PRIVATE gt_nanotype)
    set_target_properties(test_gt_nanotype PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
    if(MSVC)
        target_compile_options(test_gt_nanotype PRIVATE /utf-8 /W4)
    else()
        target_compile_options(test_gt_nanotype PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME gt_nanotype_core_tests COMMAND test_gt_nanotype)
endif()

if(GT_NANOTYPE_BUILD_BENCHMARKS)
    add_executable(gt_nano_mcu_bench_selftest
        benchmarks/mcu_board_harness/gt_nano_mcu_bench.c
        benchmarks/mcu_board_harness/host_self_test_bench.c
    )
    target_include_directories(gt_nano_mcu_bench_selftest
        PRIVATE benchmarks/mcu_board_harness
    )
    target_compile_definitions(gt_nano_mcu_bench_selftest
        PRIVATE GT_BENCH_COMPARE_LV_TINY_TTF=1
    )
    target_link_libraries(gt_nano_mcu_bench_selftest PRIVATE gt_nanotype)
    set_target_properties(gt_nano_mcu_bench_selftest PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
    if(MSVC)
        target_compile_options(gt_nano_mcu_bench_selftest PRIVATE /utf-8 /W4)
    else()
        target_compile_options(gt_nano_mcu_bench_selftest PRIVATE -Wall -Wextra)
    endif()
    if(GT_NANOTYPE_BUILD_TESTS)
        add_test(NAME gt_nanotype_mcu_bench_selftest COMMAND gt_nano_mcu_bench_selftest)
    endif()
endif()

if(GT_NANOTYPE_BUILD_EXAMPLES)
    add_executable(demo_dual_engine_switch
        examples/dual_engine_switch_poc/demo_dual_engine_switch.c
    )
    target_link_libraries(demo_dual_engine_switch PRIVATE gt_nanotype)
    set_target_properties(demo_dual_engine_switch PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
    if(MSVC)
        target_compile_options(demo_dual_engine_switch PRIVATE /utf-8 /W4)
    else()
        target_compile_options(demo_dual_engine_switch PRIVATE -Wall -Wextra)
    endif()
    if(GT_NANOTYPE_BUILD_TESTS)
        add_test(NAME gt_nanotype_dual_engine_poc COMMAND demo_dual_engine_switch)
    endif()
endif()
