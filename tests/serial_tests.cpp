// SPDX-License-Identifier: Apache-2.0

#include "steamgb/memory_bus.hpp"
#include "steamgb/local_link.hpp"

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
    auto path = std::filesystem::temp_directory_path() / "steamgb-serial-test.gb";
    std::vector<std::uint8_t> rom(0x8000U, 0);
    rom[0x147] = 0x00;
    rom[0x148] = 0x00;
    rom[0x149] = 0x00;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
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

void test_defaults_and_register_masks(steamgb::MemoryBus& bus) {
    check(bus.read8(0xFF01) == 0x00, "SB starts at its post-boot value");
    check(bus.read8(0xFF02) == 0x7E, "SC preserves its post-boot snapshot");
    bus.write8(0xFF02, 0x00);
    check(bus.read8(0xFF02) == 0x7E, "unused SC bits read as ones");
    bus.write8(0xFF02, 0xFF);
    check(bus.read8(0xFF02) == 0xFF, "SC retains only start and clock-select bits");
    bus.write8(0xFF02, 0x7C);
    check(bus.read8(0xFF02) == 0x7E, "SC writes clear the start and clock-select bits");
}

void test_internal_clock_transfer(steamgb::MemoryBus& bus) {
    bus.write8(0xFF04, 0); // Make the shared serial/DIV phase deterministic.
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF01, 0xA5);
    bus.write8(0xFF02, 0x81); // Start with the DMG internal clock.
    check(bus.read8(0xFF02) == 0xFF, "SC start bit reads set during a transfer");

    bus.tick(4095);
    check(bus.read8(0xFF02) == 0xFF, "transfer waits for all 4096 T-cycles");
    check((bus.read8(0xFF0F) & 0x08U) == 0, "serial interrupt waits for completion");

    bus.tick(1);
    check(bus.read8(0xFF01) == 0xFF, "disconnected serial input shifts in ones");
    check(bus.read8(0xFF02) == 0x7F, "SC start bit clears on completion");
    check((bus.read8(0xFF0F) & 0x08U) != 0, "completion requests serial interrupt");
    const auto output = bus.take_serial_output();
    check(output == std::vector<std::uint8_t>{0xA5}, "completed transmitted byte is drainable");
    check(bus.take_serial_output().empty(), "draining serial output empties its queue");
}

void test_internal_clock_uses_divider_phase(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    bus.write8(0xFF04, 0);
    bus.tick(509);
    bus.write8(0xFF01, 0xA5);
    bus.write8(0xFF02, 0x81);
    bus.tick(2);
    check((bus.read8(0xFF02) & 0x80U) != 0,
          "the first serial edge waits for the DIV-derived phase");
    bus.tick(1);
    check(bus.read8(0xFF01) == 0x4B,
          "the first serial bit shifts on the next DIV clock edge");
    bus.tick(7U * 512U);
    check((bus.read8(0xFF02) & 0x80U) == 0,
          "the eighth serial edge completes the phased transfer");
    check(bus.take_serial_output() == std::vector<std::uint8_t>{0xA5},
          "phased transfer preserves the byte sent to the disconnected peer");
}

void test_external_clock_waits(steamgb::MemoryBus& bus) {
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF01, 0x3C);
    bus.write8(0xFF02, 0x80); // Start with external clock selected.
    bus.tick(8192);
    check(bus.read8(0xFF02) == 0xFE, "external-clock transfer remains active during ticks");
    check(bus.read8(0xFF01) == 0x3C, "external-clock SB does not shift by itself");
    check((bus.read8(0xFF0F) & 0x08U) == 0, "pending external transfer does not interrupt");
    check(bus.take_serial_output().empty(), "pending external transfer produces no output");

    for (int bit = 0; bit < 7; ++bit) {
        check(!bus.clock_serial_external(), "first seven external edges do not complete");
    }
    check(bus.clock_serial_external(), "eighth explicit external edge completes transfer");
    check(bus.read8(0xFF01) == 0xFF, "external clock shifts supplied high input bits");
    check((bus.read8(0xFF0F) & 0x08U) != 0, "external completion requests serial interrupt");
    check(bus.take_serial_output() == std::vector<std::uint8_t>{0x3C},
          "external completion records transmitted byte");
}

void test_cgb_fast_clock(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge, steamgb::Model::cgb);
    bus.write8(0xFF04, 0);
    bus.write8(0xFF01, 0xA5);
    bus.write8(0xFF02, 0x83);
    bus.tick(16);
    bus.write8(0xFF01, 0x00);
    bus.tick(111);
    check(bus.read8(0xFF02) == 0xFF, "fast serial still active one T before completion");
    bus.tick(1);
    check(bus.read8(0xFF02) == 0x7F, "fast serial completes after 128 CPU T-cycles");
    check(bus.take_serial_output() == std::vector<std::uint8_t>{0x80},
          "serial capture records the bits actually shifted out");
    bus.write8(0xFF02, 0);
    check(bus.read8(0xFF02) == 0x7C, "CGB SC bit 1 is writable");
}

void test_local_cable(steamgb::Cartridge& cartridge, bool fast) {
    const auto model = fast ? steamgb::Model::cgb : steamgb::Model::dmg;
    steamgb::MemoryBus first(cartridge, model);
    steamgb::MemoryBus second(cartridge, model);
    {
        steamgb::LocalLinkCable cable(first, second);
        first.write8(0xFF04, 0);
        first.write8(0xFF01, 0xA5);
        second.write8(0xFF01, 0x3C);
        first.write8(0xFF02, fast ? 0x83 : 0x81);
        second.write8(0xFF02, 0x80);
        second.tick(5000);
        check(second.read8(0xFF01) == 0x3C, "a linked external clock still waits for its peer");
        first.tick(fast ? 128 : 4096);
        check(first.read8(0xFF01) == 0x3C && second.read8(0xFF01) == 0xA5,
              "a local cable exchanges both bytes on the driving clock's eight edges");
        check((first.read8(0xFF0F) & 8U) && (second.read8(0xFF0F) & 8U),
              "both linked systems receive a serial completion interrupt");

        second.write8(0xFF04, 0);
        first.write8(0xFF01, 0x19);
        second.write8(0xFF01, 0xE2);
        first.write8(0xFF02, 0x80);
        second.write8(0xFF02, fast ? 0x83 : 0x81);
        second.tick(fast ? 128 : 4096);
        check(first.read8(0xFF01) == 0xE2 && second.read8(0xFF01) == 0x19,
              "either end of the cable can drive its clock");
    }
    first.write8(0xFF02, 0x81);
    first.tick(4096);
    check(first.read8(0xFF01) == 0xFF, "disconnecting the cable restores idle-high input");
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

    steamgb::MemoryBus bus(cartridge);
    test_defaults_and_register_masks(bus);
    test_internal_clock_transfer(bus);
    test_internal_clock_uses_divider_phase(cartridge);
    test_external_clock_waits(bus);
    test_cgb_fast_clock(cartridge);
    test_local_cable(cartridge, false);
    test_local_cable(cartridge, true);
    return failures == 0 ? 0 : 1;
}
