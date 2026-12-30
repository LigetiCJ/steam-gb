// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/memory_bus.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::filesystem::path make_rom() {
    const auto path =
        std::filesystem::temp_directory_path() / "steamgb-timer-reload-test.gb";
    std::vector<std::uint8_t> rom(0x8000U, 0);
    rom[0x147] = 0x00;
    rom[0x148] = 0x00;
    rom[0x149] = 0x00;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14CU; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x14D] = checksum;

    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

void prepare_overflow(steamgb::MemoryBus& bus, std::uint8_t modulo) {
    bus.write8(0xFF04, 0);
    bus.write8(0xFF05, 0xFF);
    bus.write8(0xFF06, modulo);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF07, 0x05); // Enabled, divider bit 3 (falling edge every 16 T-cycles).
    bus.tick(15);
}

void test_tima_write_in_overflow_cycle(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    prepare_overflow(bus, 0xA5);

    bus.tick(1); // Overflow occurs; cycle A remains pending for four T-cycles.
    bus.write8(0xFF05, 0x42);
    check(bus.read8(0xFF05) == 0x42,
          "TIMA write in overflow cycle A replaces the zero value");
    bus.tick(4);
    check(bus.read8(0xFF05) == 0x42,
          "TIMA write in overflow cycle A cancels the pending reload");
    check((bus.read8(0xFF0F) & 0x04U) == 0,
          "TIMA write in overflow cycle A suppresses the timer interrupt");
}

void test_tima_write_in_reload_cycle(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    prepare_overflow(bus, 0xA5);
    bus.tick(1);
    bus.tick(4);
    check(bus.read8(0xFF05) == 0xA5,
          "reload cycle B loads TMA before its register-write window");

    bus.write8(0xFF05, 0x42);
    bus.tick(3);
    check(bus.read8(0xFF05) == 0xA5,
          "TIMA write in reload cycle B is ignored");
    check((bus.read8(0xFF0F) & 0x04U) != 0,
          "timer interrupt is requested when reload cycle B completes");
    bus.tick(1);
    check(bus.read8(0xFF05) == 0xA5,
          "ignored TIMA write does not disturb the reloaded value");
    check((bus.read8(0xFF0F) & 0x04U) != 0,
          "TIMA reload cycle B requests the timer interrupt");
}

void test_tma_write_in_reload_cycle(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    prepare_overflow(bus, 0x17);
    bus.tick(1);
    bus.tick(4);

    bus.write8(0xFF06, 0xD3);
    check(bus.read8(0xFF06) == 0xD3,
          "TMA write during reload cycle B updates TMA");
    check(bus.read8(0xFF05) == 0xD3,
          "TMA write during reload cycle B updates TIMA's load value");
    bus.tick(4);
    check(bus.read8(0xFF05) == 0xD3,
          "reload cycle B loads the newly written TMA value");
    check((bus.read8(0xFF0F) & 0x04U) != 0,
          "TMA write during reload cycle B does not suppress the timer interrupt");
}

} // namespace

int main() {
    const auto path = make_rom();
    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        std::cerr << "Could not load test cartridge: " << error << '\n';
        std::filesystem::remove(path);
        return 1;
    }
    std::filesystem::remove(path);

    test_tima_write_in_overflow_cycle(cartridge);
    test_tima_write_in_reload_cycle(cartridge);
    test_tma_write_in_reload_cycle(cartridge);
    return failures == 0 ? 0 : 1;
}
