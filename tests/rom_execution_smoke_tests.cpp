// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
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

std::filesystem::path make_program_rom() {
    std::vector<std::uint8_t> rom(0x8000, 0);

    // LD A,$42; LD ($C000),A; JR -2
    rom[0x0100] = 0x3E;
    rom[0x0101] = 0x42;
    rom[0x0102] = 0xEA;
    rom[0x0103] = 0x00;
    rom[0x0104] = 0xC0;
    rom[0x0105] = 0x18;
    rom[0x0106] = 0xFE;

    rom[0x0147] = 0x00;
    rom[0x0148] = 0x00;
    rom[0x0149] = 0x00;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x0134; address <= 0x014C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x014D] = checksum;

    const auto path =
        std::filesystem::temp_directory_path() / "steamgb-cpu-bus-smoke.gb";
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

std::filesystem::path make_graphics_rom() {
    std::vector<std::uint8_t> rom(0x8000, 0);
    rom[0x0100] = 0xC3; // JP $0150
    rom[0x0101] = 0x50;
    rom[0x0102] = 0x01;

    std::size_t pc = 0x0150;
    const auto emit = [&](std::uint8_t value) {
        rom[pc++] = value;
    };
    const auto emit_load_a = [&](std::uint8_t value) {
        emit(0x3E); // LD A, d8
        emit(value);
    };
    const auto emit_store_a = [&](std::uint16_t address) {
        emit(0xEA); // LD (a16), A
        emit(static_cast<std::uint8_t>(address));
        emit(static_cast<std::uint8_t>(address >> 8U));
    };

    emit_load_a(0x00);
    emit(0xE0); // LDH (LCDC), A: disable LCD for VRAM setup.
    emit(0x40);
    for (std::uint16_t row = 0; row < 8; ++row) {
        const auto address = static_cast<std::uint16_t>(0x8000U + row * 2U);
        emit_load_a(0xFF); // All low bitplanes set: color ID 1 across the row.
        emit_store_a(address);
        emit_load_a(0x00);
        emit_store_a(static_cast<std::uint16_t>(address + 1U));
    }
    emit_load_a(0xE4); // Identity BGP mapping.
    emit(0xE0);
    emit(0x47);
    emit_load_a(0x91); // LCD on, BG enabled, unsigned tile data.
    emit(0xE0);
    emit(0x40);
    emit(0x18); // JR -2
    emit(0xFE);

    rom[0x0147] = 0x00;
    rom[0x0148] = 0x00;
    rom[0x0149] = 0x00;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x0134; address <= 0x014C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x014D] = checksum;

    const auto path =
        std::filesystem::temp_directory_path() / "steamgb-ppu-render-smoke.gb";
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

void test_cpu_executes_cartridge_program_on_memory_bus() {
    const auto path = make_program_rom();
    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        check(false, "generated cartridge ROM loads");
        std::cerr << error << '\n';
        std::filesystem::remove(path);
        return;
    }
    std::filesystem::remove(path);

    steamgb::MemoryBus bus(cartridge);
    steamgb::Cpu cpu;
    cpu.reset_dmg();

    check(cpu.step(bus) == 8, "CPU executes LD A,d8 from the cartridge");
    check(cpu.registers().a == 0x42, "cartridge immediate is loaded into A");
    check(cpu.step(bus) == 16, "CPU executes LD (a16),A through the bus");
    check(bus.read8(0xC000) == 0x42, "cartridge program writes WRAM");
    check(cpu.step(bus) == 12, "CPU executes a relative branch from the cartridge");
    check(cpu.registers().pc == 0x0105, "relative branch loops to its own opcode");
}

void test_generated_rom_produces_a_rendered_frame() {
    const auto path = make_graphics_rom();
    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        check(false, "generated graphics cartridge ROM loads");
        std::cerr << error << '\n';
        std::filesystem::remove(path);
        return;
    }
    std::filesystem::remove(path);

    steamgb::MemoryBus bus(cartridge);
    steamgb::Cpu cpu;
    cpu.reset_dmg();

    bool completed_frame = false;
    for (std::size_t instruction = 0; instruction < 100'000; ++instruction) {
        (void)cpu.step(bus);
        if (bus.consume_frame_ready()) {
            completed_frame = true;
            break;
        }
    }
    check(completed_frame, "CPU-executed ROM reaches a PPU frame boundary");
    if (!completed_frame) {
        return;
    }

    const auto frame = bus.frame_rgba();
    check(frame.size() == 160U * 144U * 4U, "runtime frame has fixed RGBA size");
    check(frame[0] == 170 && frame[1] == 170 && frame[2] == 170 && frame[3] == 255,
          "ROM-written tile, map, and palette reach the rendered framebuffer");
}

} // namespace

int main() {
    test_cpu_executes_cartridge_program_on_memory_bus();
    test_generated_rom_produces_a_rendered_frame();
    return failures == 0 ? 0 : 1;
}
