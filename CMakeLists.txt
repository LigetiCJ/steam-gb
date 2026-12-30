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

add_library(steamgb_core
    src/core/apu.cpp
    src/core/cartridge.cpp
    src/core/cpu.cpp
    src/core/memory_bus.cpp
    src/core/ppu.cpp
    src/core/serial.cpp
    src/services/achievement_profile.cpp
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
    find_package(SDL3 CONFIG REQUIRED)

    add_executable(steam-gb src/main.cpp)
    target_link_libraries(steam-gb PRIVATE steamgb_core SDL3::SDL3)
    target_compile_features(steam-gb PRIVATE cxx_std_20)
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
