# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.24)

project(steam_gb
    VERSION 0.1.0
    DESCRIPTION "Native Game Boy and Game Boy Color emulator runtime"
    LANGUAGES CXX
)

include(CTest)

option(STEAMGB_BUILD_APP "Build the SDL application shell" ON)
option(STEAMGB_BUILD_TESTS "Build core tests" ${BUILD_TESTING})
option(STEAMGB_BUILD_ROM_TEST_RUNNER "Build the development-only Mooneye ROM runner" OFF)
option(STEAMGB_PACKAGE_APP "Build a redistributable application with static SDL3" OFF)
set(STEAMGB_GAME_ROM "" CACHE FILEPATH "Single approved ROM for a product build")
set(STEAMGB_GAME_PROFILE "" CACHE FILEPATH "Reviewed achievement profile to compile into the product")
set(STEAMGB_STEAM_APP_ID "0" CACHE STRING "Fixed Steam App ID, or 0 for an offline product")
set(STEAMGB_STEAMWORKS_SDK "" CACHE PATH "Root of the official Steamworks SDK (optional)")
set(STEAMGB_OPENSSL_LICENSE "" CACHE FILEPATH "License file of the OpenSSL used in a product package")

if(MSVC)
    # Some PPU conformance tests keep several framebuffers on the stack.
    add_link_options(/STACK:8388608)
    if(STEAMGB_PACKAGE_APP)
        set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
endif()

add_library(steamgb_core
    src/core/apu.cpp
    src/core/cartridge.cpp
    src/core/huc3.cpp
    src/core/mbc6.cpp
    src/core/mbc7.cpp
    src/core/pocket_camera.cpp
    src/core/tama5.cpp
    src/core/cpu.cpp
    src/core/local_link.cpp
    src/core/memory_bus.cpp
    src/core/ppu.cpp
    src/core/serial.cpp
    src/services/achievement_file.cpp
    src/services/achievement_profile.cpp
    src/services/local_achievements.cpp
    src/services/steam_achievements.cpp
    src/services/battery_save.cpp
)

target_include_directories(steamgb_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(steamgb_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(steamgb_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(steamgb_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(STEAMGB_BUILD_APP)
    if(STEAMGB_PACKAGE_APP)
        include(FetchContent)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(sdl3
            URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
            URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(sdl3)
    else()
        find_package(SDL3 CONFIG REQUIRED)
    endif()

    add_executable(steam-gb
        src/main.cpp
        src/frontend/settings.cpp
        src/frontend/settings_menu.cpp
    )
    target_link_libraries(steam-gb PRIVATE steamgb_core SDL3::SDL3)
    target_compile_features(steam-gb PRIVATE cxx_std_20)
    target_compile_definitions(steam-gb PRIVATE STEAMGB_VERSION="${PROJECT_VERSION}")

    if(STEAMGB_PACKAGE_APP)
        if(APPLE)
            set_target_properties(steam-gb PROPERTIES
                MACOSX_BUNDLE TRUE
                OUTPUT_NAME "Steam GB"
                MACOSX_BUNDLE_GUI_IDENTIFIER "com.steamgb.player"
                MACOSX_BUNDLE_BUNDLE_NAME "Steam GB"
                MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            )
        endif()
        install(TARGETS steam-gb RUNTIME DESTINATION . BUNDLE DESTINATION .)
        install(FILES LICENSE README.md THIRD_PARTY_NOTICES.md DESTINATION .)
        install(FILES "${sdl3_SOURCE_DIR}/LICENSE.txt" DESTINATION licenses RENAME SDL3.txt)
        install(FILES "${sdl3_SOURCE_DIR}/src/hidapi/LICENSE-bsd.txt"
            DESTINATION licenses RENAME SDL3-HIDAPI.txt)
        install(FILES "${sdl3_SOURCE_DIR}/src/video/yuv2rgb/LICENSE"
            DESTINATION licenses RENAME SDL3-YUV2RGB.txt)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            file(GLOB wayland_protocols "${sdl3_SOURCE_DIR}/wayland-protocols/*.xml")
            set(wayland_notices "${CMAKE_CURRENT_BINARY_DIR}/SDL3-Wayland-notices.txt")
            file(WRITE "${wayland_notices}" "Wayland protocol notices from bundled SDL3\n")
            foreach(protocol IN LISTS wayland_protocols)
                file(READ "${protocol}" protocol_xml)
                string(REGEX MATCH "<copyright>([^<]+)</copyright>" notice "${protocol_xml}")
                if(notice)
                    get_filename_component(protocol_name "${protocol}" NAME)
                    file(APPEND "${wayland_notices}" "\n${protocol_name}\n${CMAKE_MATCH_1}\n")
                endif()
            endforeach()
            install(FILES "${wayland_notices}" DESTINATION licenses)
        endif()
    endif()
    if(STEAMGB_GAME_ROM)
        include(cmake/SteamProduct.cmake)
        steamgb_configure_product(steam-gb)
    elseif(STEAMGB_GAME_PROFILE OR STEAMGB_STEAMWORKS_SDK OR NOT STEAMGB_STEAM_APP_ID STREQUAL "0")
        message(FATAL_ERROR "Product-specific settings require STEAMGB_GAME_ROM.")
    endif()
    if(STEAMGB_BUILD_TESTS)
        add_executable(steamgb_player_settings_tests
            tests/player_settings_tests.cpp src/frontend/settings.cpp
        )
        target_include_directories(steamgb_player_settings_tests PRIVATE src)
        target_link_libraries(steamgb_player_settings_tests PRIVATE SDL3::SDL3)
        target_compile_features(steamgb_player_settings_tests PRIVATE cxx_std_20)
        add_test(NAME steamgb_player_settings_tests COMMAND steamgb_player_settings_tests)
    endif()
endif()

if(STEAMGB_BUILD_ROM_TEST_RUNNER)
    add_executable(steamgb-mooneye-runner tools/mooneye_test_runner.cpp)
    target_link_libraries(steamgb-mooneye-runner PRIVATE steamgb_core)
    target_compile_features(steamgb-mooneye-runner PRIVATE cxx_std_20)

    add_executable(steamgb-render-rom-frame tools/render_rom_frame.cpp)
    target_link_libraries(steamgb-render-rom-frame PRIVATE steamgb_core)
    target_compile_features(steamgb-render-rom-frame PRIVATE cxx_std_20)

    add_executable(steamgb-serial-rom-runner tools/serial_rom_runner.cpp)
    target_link_libraries(steamgb-serial-rom-runner PRIVATE steamgb_core)
    target_compile_features(steamgb-serial-rom-runner PRIVATE cxx_std_20)
endif()

if(STEAMGB_BUILD_TESTS)
    add_executable(steamgb_battery_save_tests tests/battery_save_tests.cpp)
    target_link_libraries(steamgb_battery_save_tests PRIVATE steamgb_core)
    add_test(NAME steamgb_battery_save_tests COMMAND steamgb_battery_save_tests)

    add_executable(steamgb_core_tests
        tests/core_tests.cpp
    )
    target_link_libraries(steamgb_core_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_core_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_core_tests COMMAND steamgb_core_tests)

    add_executable(steamgb_memory_bus_tests
        tests/memory_bus_tests.cpp
    )
    target_link_libraries(steamgb_memory_bus_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_memory_bus_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_memory_bus_tests COMMAND steamgb_memory_bus_tests)

    add_executable(steamgb_timer_reload_tests
        tests/timer_reload_tests.cpp
    )
    target_link_libraries(steamgb_timer_reload_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_timer_reload_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_timer_reload_tests COMMAND steamgb_timer_reload_tests)

    add_executable(steamgb_oam_dma_arbitration_tests
        tests/oam_dma_arbitration_tests.cpp
    )
    target_link_libraries(steamgb_oam_dma_arbitration_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_oam_dma_arbitration_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_oam_dma_arbitration_tests COMMAND steamgb_oam_dma_arbitration_tests)

    add_executable(steamgb_serial_tests
        tests/serial_tests.cpp
    )
    target_link_libraries(steamgb_serial_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_serial_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_serial_tests COMMAND steamgb_serial_tests)

    add_executable(steamgb_local_link_rom_tests tests/local_link_rom_tests.cpp)
    target_link_libraries(steamgb_local_link_rom_tests PRIVATE steamgb_core)
    add_test(NAME steamgb_local_link_rom_tests COMMAND steamgb_local_link_rom_tests)

    add_executable(steamgb_achievement_profile_tests
        tests/achievement_profile_tests.cpp
    )
    target_link_libraries(steamgb_achievement_profile_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_achievement_profile_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_achievement_profile_tests COMMAND steamgb_achievement_profile_tests)

    add_executable(steamgb_steamworks_smoke_tests tests/steamworks_smoke_tests.cpp)
    target_link_libraries(steamgb_steamworks_smoke_tests PRIVATE steamgb_core)
    add_test(NAME steamgb_steamworks_smoke_dmg COMMAND steamgb_steamworks_smoke_tests dmg)
    add_test(NAME steamgb_steamworks_smoke_cgb COMMAND steamgb_steamworks_smoke_tests cgb)

    add_executable(steamgb_cpu_regression_tests
        tests/cpu_regression_tests.cpp
    )
    target_link_libraries(steamgb_cpu_regression_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_cpu_regression_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_cpu_regression_tests COMMAND steamgb_cpu_regression_tests)

    add_executable(steamgb_cpu_conformance_tests
        tests/cpu_conformance_tests.cpp
    )
    target_link_libraries(steamgb_cpu_conformance_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_cpu_conformance_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_cpu_conformance_tests COMMAND steamgb_cpu_conformance_tests)

    add_executable(steamgb_blargg_timing_tests
        tests/blargg_timing_regression_tests.cpp
    )
    target_link_libraries(steamgb_blargg_timing_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_blargg_timing_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_blargg_timing_tests COMMAND steamgb_blargg_timing_tests)

    add_executable(steamgb_mapper_regression_tests
        tests/mapper_regression_tests.cpp
    )
    target_link_libraries(steamgb_mapper_regression_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_mapper_regression_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_mapper_regression_tests COMMAND steamgb_mapper_regression_tests)

    add_executable(steamgb_mbc3_tests
        tests/mbc3_tests.cpp
    )
    target_link_libraries(steamgb_mbc3_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_mbc3_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_mbc3_tests COMMAND steamgb_mbc3_tests)

    add_executable(steamgb_mooneye_mbc5_tests
        tests/mooneye_mbc5_tests.cpp
    )
    target_link_libraries(steamgb_mooneye_mbc5_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_mooneye_mbc5_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_mooneye_mbc5_tests COMMAND steamgb_mooneye_mbc5_tests)

    add_executable(steamgb_rom_execution_smoke_tests
        tests/rom_execution_smoke_tests.cpp
    )
    target_link_libraries(steamgb_rom_execution_smoke_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_rom_execution_smoke_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_rom_execution_smoke_tests COMMAND steamgb_rom_execution_smoke_tests)

    add_executable(steamgb_apu_tests
        tests/apu_tests.cpp
    )
    target_link_libraries(steamgb_apu_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_apu_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_apu_tests COMMAND steamgb_apu_tests)

    add_executable(steamgb_ppu_tests
        tests/ppu_tests.cpp
    )
    target_link_libraries(steamgb_ppu_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_ppu_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_ppu_tests COMMAND steamgb_ppu_tests)

    add_executable(steamgb_cgb_tests
        tests/cgb_tests.cpp
    )
    target_link_libraries(steamgb_cgb_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_cgb_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_cgb_tests COMMAND steamgb_cgb_tests)

    add_executable(steamgb_oam_corruption_tests
        tests/oam_corruption_tests.cpp
    )
    target_link_libraries(steamgb_oam_corruption_tests PRIVATE steamgb_core)
    target_compile_features(steamgb_oam_corruption_tests PRIVATE cxx_std_20)
    add_test(NAME steamgb_oam_corruption_tests COMMAND steamgb_oam_corruption_tests)
endif()
