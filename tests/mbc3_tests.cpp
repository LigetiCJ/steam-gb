// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/memory_bus.hpp"

#include <algorithm>
#include <array>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t kCyclesPerSecond = 4'194'304;

std::filesystem::path write_rom(std::uint8_t type, std::uint8_t ram_size_code) {
    constexpr std::size_t bank_size = 0x4000;
    constexpr std::size_t bank_count = 4;
    std::vector<std::uint8_t> rom(bank_size * bank_count, 0);
    for (std::size_t bank = 0; bank < bank_count; ++bank) {
        std::fill(
            rom.begin() + static_cast<std::ptrdiff_t>(bank * bank_size),
            rom.begin() + static_cast<std::ptrdiff_t>((bank + 1) * bank_size),
            static_cast<std::uint8_t>(bank)
        );
    }
    rom[0x143] = 0;
    rom[0x147] = type;
    rom[0x148] = 1; // Four 16 KiB ROM banks.
    rom[0x149] = ram_size_code;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x14D] = checksum;

    const auto path = std::filesystem::temp_directory_path() /
        ("steamgb_mbc3_" + std::to_string(type) + ".gb");
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    assert(output.good());
    return path;
}

steamgb::Cartridge load_cartridge(std::uint8_t type, std::uint8_t ram_code) {
    const auto path = write_rom(type, ram_code);
    steamgb::Cartridge cartridge;
    std::string error;
    assert(steamgb::Cartridge::load(path, cartridge, error));
    std::filesystem::remove(path);
    return cartridge;
}

void enable(steamgb::Cartridge& cartridge) {
    cartridge.write(0x0000, 0x0A);
}

void select_rtc(steamgb::Cartridge& cartridge, std::uint8_t reg) {
    cartridge.write(0x4000, reg);
}

void latch_rtc(steamgb::Cartridge& cartridge) {
    cartridge.write(0x6000, 0x00);
    cartridge.write(0x6000, 0x01);
}

std::uint8_t rtc_read(steamgb::Cartridge& cartridge, std::uint8_t reg) {
    select_rtc(cartridge, reg);
    return cartridge.read(0xA000);
}

void rtc_write(
    steamgb::Cartridge& cartridge,
    std::uint8_t reg,
    std::uint8_t value
) {
    select_rtc(cartridge, reg);
    cartridge.write(0xA000, value);
}

void test_header_capabilities_and_rom_bank() {
    auto timer_battery = load_cartridge(0x0F, 0);
    assert(timer_battery.header().mapper == steamgb::MapperType::mbc3);
    assert(timer_battery.header().battery_backed);
    assert(timer_battery.header().rtc_backed);
    assert(timer_battery.header().ram_size == 0);

    auto timer_ram_battery = load_cartridge(0x10, 3);
    assert(timer_ram_battery.header().battery_backed);
    assert(timer_ram_battery.header().rtc_backed);
    assert(timer_ram_battery.header().ram_size == 32U * 1024U);

    auto plain_mbc3 = load_cartridge(0x11, 0);
    assert(!plain_mbc3.header().battery_backed);
    assert(!plain_mbc3.header().rtc_backed);

    auto ram_mbc3 = load_cartridge(0x12, 2);
    assert(!ram_mbc3.header().battery_backed);
    assert(!ram_mbc3.header().rtc_backed);
    assert(ram_mbc3.header().ram_size == 8U * 1024U);

    auto battery_ram_mbc3 = load_cartridge(0x13, 3);
    assert(battery_ram_mbc3.header().battery_backed);
    assert(!battery_ram_mbc3.header().rtc_backed);

    timer_ram_battery.write(0x2000, 0);
    assert(timer_ram_battery.read(0x4000) == 1);
    timer_ram_battery.write(0x2000, 3);
    assert(timer_ram_battery.read(0x4000) == 3);
}

void test_ram_banks_and_gate() {
    auto cartridge = load_cartridge(0x10, 3);
    assert(cartridge.read(0xA000) == 0xFF);
    cartridge.write(0xA000, 0x55);
    enable(cartridge);

    for (std::uint8_t bank = 0; bank < 4; ++bank) {
        cartridge.write(0x4000, bank);
        cartridge.write(0xA000, static_cast<std::uint8_t>(0xA0U + bank));
    }
    for (std::uint8_t bank = 0; bank < 4; ++bank) {
        cartridge.write(0x4000, bank);
        assert(cartridge.read(0xA000) == static_cast<std::uint8_t>(0xA0U + bank));
    }

    cartridge.write(0x0000, 0);
    assert(cartridge.read(0xA000) == 0xFF);
    cartridge.write(0x0000, 0x0A);
    cartridge.write(0x4000, 0);
    assert(cartridge.read(0xA000) == 0xA0);
}

void test_rtc_latch_and_rollovers() {
    auto cartridge = load_cartridge(0x0F, 0);
    enable(cartridge);

    rtc_write(cartridge, 0x08, 59);
    rtc_write(cartridge, 0x09, 0);
    latch_rtc(cartridge);
    cartridge.tick(kCyclesPerSecond);
    assert(rtc_read(cartridge, 0x08) == 59); // Latched value stays stable.
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 0);
    assert(rtc_read(cartridge, 0x09) == 1);

    rtc_write(cartridge, 0x08, 59);
    rtc_write(cartridge, 0x09, 59);
    rtc_write(cartridge, 0x0A, 23);
    rtc_write(cartridge, 0x0B, 0);
    rtc_write(cartridge, 0x0C, 0);
    cartridge.tick(kCyclesPerSecond);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 0);
    assert(rtc_read(cartridge, 0x09) == 0);
    assert(rtc_read(cartridge, 0x0A) == 0);
    assert(rtc_read(cartridge, 0x0B) == 1);

    rtc_write(cartridge, 0x08, 59);
    rtc_write(cartridge, 0x09, 59);
    rtc_write(cartridge, 0x0A, 23);
    rtc_write(cartridge, 0x0B, 0xFF);
    rtc_write(cartridge, 0x0C, 0x01);
    cartridge.tick(kCyclesPerSecond);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x0B) == 0);
    assert(rtc_read(cartridge, 0x0C) == 0x80U);
    cartridge.tick(kCyclesPerSecond);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x0C) == 0x80U); // Carry is sticky.
}

void test_rtc_register_masks() {
    auto cartridge = load_cartridge(0x0F, 0);
    enable(cartridge);

    constexpr std::array<std::uint8_t, 5> masks{0x3F, 0x3F, 0x1F, 0xFF, 0xC1};
    for (std::uint8_t reg = 0x08; reg <= 0x0C; ++reg) {
        rtc_write(cartridge, reg, 0xFF);
    }
    latch_rtc(cartridge);
    for (std::uint8_t reg = 0x08; reg <= 0x0C; ++reg) {
        assert(rtc_read(cartridge, reg) == masks[reg - 0x08]);
        rtc_write(cartridge, reg, 0);
        assert(rtc_read(cartridge, reg) == masks[reg - 0x08]);
    }
    latch_rtc(cartridge);
    for (std::uint8_t reg = 0x08; reg <= 0x0C; ++reg) {
        assert(rtc_read(cartridge, reg) == 0);
    }
}

void test_rtc_out_of_range_counters() {
    auto cartridge = load_cartridge(0x0F, 0);
    enable(cartridge);
    rtc_write(cartridge, 0x0B, 42);
    rtc_write(cartridge, 0x0C, 1);

    using Time = std::array<std::uint8_t, 3>; // Seconds, minutes, hours.
    struct TickCase {
        Time before;
        Time after;
    };
    constexpr TickCase cases[] = {
        {{60, 61, 30}, {61, 61, 30}},
        {{59, 62, 30}, {0, 63, 30}},
        {{59, 59, 30}, {0, 0, 31}},
        {{63, 59, 23}, {0, 59, 23}},
        {{59, 63, 23}, {0, 0, 23}},
        {{59, 59, 31}, {0, 0, 0}},
    };
    for (const auto& test : cases) {
        for (std::uint8_t reg = 0x08; reg <= 0x0A; ++reg) {
            rtc_write(cartridge, reg, test.before[reg - 0x08]);
        }
        cartridge.tick(kCyclesPerSecond);
        latch_rtc(cartridge);
        for (std::uint8_t reg = 0x08; reg <= 0x0A; ++reg) {
            assert(rtc_read(cartridge, reg) == test.after[reg - 0x08]);
        }
        assert(rtc_read(cartridge, 0x0B) == 42);
        assert(rtc_read(cartridge, 0x0C) == 1);
    }
}

void test_rtc_subsecond_writes() {
    auto cartridge = load_cartridge(0x0F, 0);
    enable(cartridge);
    constexpr auto half_second = kCyclesPerSecond / 2;

    cartridge.tick(half_second);
    rtc_write(cartridge, 0x08, 0); // Even a write of the same value resets the phase.
    cartridge.tick(kCyclesPerSecond - 1);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 0);
    cartridge.tick(1);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 1);

    for (std::uint8_t reg = 0x09; reg <= 0x0C; ++reg) {
        cartridge.tick(half_second);
        rtc_write(cartridge, reg, 0);
        cartridge.tick(half_second - 1);
        latch_rtc(cartridge);
        const auto seconds = rtc_read(cartridge, 0x08);
        assert(seconds == reg - 0x08);
        cartridge.tick(1);
        latch_rtc(cartridge);
        assert(rtc_read(cartridge, 0x08) == seconds + 1);
    }

    cartridge.tick(half_second);
    rtc_write(cartridge, 0x0C, 0x40);
    cartridge.tick(2U * kCyclesPerSecond);
    rtc_write(cartridge, 0x0C, 0);
    cartridge.tick(half_second - 1);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 5);
    cartridge.tick(1);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 6);
}

void test_halt_resume_timerless_and_bus_tick() {
    auto cartridge = load_cartridge(0x0F, 0);
    enable(cartridge);
    rtc_write(cartridge, 0x08, 7);
    rtc_write(cartridge, 0x0C, 0x40);
    cartridge.tick(kCyclesPerSecond * 2U);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 7);
    rtc_write(cartridge, 0x0C, 0);
    cartridge.tick(kCyclesPerSecond);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 8);

    steamgb::MemoryBus bus(cartridge);
    bus.tick(kCyclesPerSecond);
    latch_rtc(cartridge);
    assert(rtc_read(cartridge, 0x08) == 9);

    auto timerless = load_cartridge(0x12, 2);
    enable(timerless);
    rtc_write(timerless, 0x08, 41);
    timerless.tick(kCyclesPerSecond * 5U);
    assert(timerless.read(0xA000) == 0xFF);
    select_rtc(timerless, 0);
    assert(timerless.read(0xA000) == 0xFF);
    timerless.write(0x4000, 0);
    timerless.write(0xA000, 0x6C);
    assert(timerless.read(0xA000) == 0x6C);
}

} // namespace

int main() {
    test_header_capabilities_and_rom_bank();
    test_ram_banks_and_gate();
    test_rtc_latch_and_rollovers();
    test_rtc_register_masks();
    test_rtc_out_of_range_counters();
    test_rtc_subsecond_writes();
    test_halt_resume_timerless_and_bus_tick();
    std::cout << "MBC3 tests passed\n";
}
