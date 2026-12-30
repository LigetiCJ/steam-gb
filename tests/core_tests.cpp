// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

int failures = 0;

class TestBus final : public steamgb::CpuBus {
public:
    [[nodiscard]] std::uint8_t read8(std::uint16_t address) override {
        return memory[address];
    }

    void write8(std::uint16_t address, std::uint8_t value) override {
        memory[address] = value;
    }

    void tick(std::uint32_t t_cycles) override {
        cycles += t_cycles;
    }

    std::array<std::uint8_t, 0x10000> memory{};
    std::uint64_t cycles{};
};

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void write_header_checksum(std::vector<std::uint8_t>& rom) {
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x14D] = checksum;
}

std::filesystem::path write_test_rom(
    const std::string& name,
    std::size_t banks,
    std::uint8_t mapper,
    std::uint8_t rom_size_code,
    std::uint8_t ram_size_code
) {
    auto rom = std::vector<std::uint8_t>(banks * 0x4000U, 0x00);
    for (std::size_t bank = 0; bank < banks; ++bank) {
        rom[bank * 0x4000U] = static_cast<std::uint8_t>(bank);
    }
    constexpr std::string_view title = "STEAMGB TEST";
    for (std::size_t i = 0; i < title.size(); ++i) {
        rom[0x134U + i] = static_cast<std::uint8_t>(title[i]);
    }
    rom[0x147] = mapper;
    rom[0x148] = rom_size_code;
    rom[0x149] = ram_size_code;
    write_header_checksum(rom);

    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

void test_rom_only_load_and_reads() {
    const auto path = write_test_rom("steamgb-rom-only-test.gb", 2, 0x00, 0x00, 0x00);
    steamgb::Cartridge cartridge;
    std::string error;
    check(steamgb::Cartridge::load(path, cartridge, error), "ROM-only image loads");
    check(cartridge.header().title == "STEAMGB TEST", "title is parsed");
    check(cartridge.header().header_checksum_valid, "header checksum is checked");
    check(cartridge.read(0x0000) == 0, "fixed ROM bank maps bank 0");
    check(cartridge.read(0x4000) == 1, "switchable window maps bank 1");
    std::filesystem::remove(path);
}

void test_mbc1_banking_and_ram() {
    const auto path = write_test_rom("steamgb-mbc1-test.gb", 4, 0x03, 0x01, 0x03);
    steamgb::Cartridge cartridge;
    std::string error;
    check(steamgb::Cartridge::load(path, cartridge, error), "MBC1 image loads");
    check(cartridge.read(0x4000) == 1, "MBC1 starts in ROM bank 1");
    cartridge.write(0x2000, 2);
    check(cartridge.read(0x4000) == 2, "MBC1 switches the lower ROM bank");
    cartridge.write(0x2000, 0);
    check(cartridge.read(0x4000) == 1, "MBC1 remaps bank zero to bank one");
    check(cartridge.read(0xA000) == 0xFF, "MBC1 RAM starts disabled");
    cartridge.write(0x0000, 0x0A);
    cartridge.write(0xA000, 0x5A);
    check(cartridge.read(0xA000) == 0x5A, "enabled MBC1 RAM reads and writes");
    std::filesystem::remove(path);
}

void test_rejects_short_rom() {
    const auto path = std::filesystem::temp_directory_path() / "steamgb-short-test.gb";
    {
        std::ofstream output(path, std::ios::binary);
        const std::array<char, 8> bytes{};
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    steamgb::Cartridge cartridge;
    std::string error;
    check(!steamgb::Cartridge::load(path, cartridge, error), "short ROM is rejected");
    check(!error.empty(), "load failure explains why");
    std::filesystem::remove(path);
}

void test_cpu_arithmetic_and_timing() {
    TestBus bus;
    bus.memory[0x0100] = 0x3E; // LD A, $0F
    bus.memory[0x0101] = 0x0F;
    bus.memory[0x0102] = 0xC6; // ADD A, $01
    bus.memory[0x0103] = 0x01;
    bus.memory[0x0104] = 0x27; // DAA

    steamgb::Cpu cpu;
    cpu.reset_dmg();
    check(cpu.step(bus) == 8, "LD A, d8 takes 8 T-cycles");
    check(cpu.registers().a == 0x0F, "LD A, d8 loads the immediate");
    check(cpu.step(bus) == 8, "ADD A, d8 takes 8 T-cycles");
    check(cpu.registers().a == 0x10, "ADD A, d8 computes the result");
    check((cpu.registers().f & steamgb::Cpu::kFlagHalfCarry) != 0,
          "ADD A, d8 sets half carry");
    check(cpu.step(bus) == 4, "DAA takes 4 T-cycles");
    check(cpu.registers().a == 0x16, "DAA adjusts packed BCD result");
}

void test_cpu_conditional_relative_jump() {
    TestBus bus;
    bus.memory[0x0100] = 0x20; // JR NZ, +2
    bus.memory[0x0101] = 0x02;
    steamgb::Cpu cpu;
    cpu.reset_dmg();
    cpu.registers().f = steamgb::Cpu::kFlagZero;
    check(cpu.step(bus) == 8, "untaken JR condition uses 8 T-cycles");
    check(cpu.registers().pc == 0x0102, "untaken JR advances past its operand");

    cpu.reset_dmg();
    cpu.registers().f = 0;
    check(cpu.step(bus) == 12, "taken JR condition uses 12 T-cycles");
    check(cpu.registers().pc == 0x0104, "taken JR applies signed displacement");
}

void test_cpu_cb_and_memory_operations() {
    TestBus bus;
    bus.memory[0x0100] = 0xCB; // SET 0, B
    bus.memory[0x0101] = 0xC0;
    bus.memory[0x0102] = 0xCB; // BIT 7, B
    bus.memory[0x0103] = 0x78;
    bus.memory[0x0104] = 0x34; // INC (HL)
    steamgb::Cpu cpu;
    cpu.reset_dmg();

    check(cpu.step(bus) == 8, "CB register operation takes 8 T-cycles");
    check(cpu.registers().b == 1, "CB SET modifies the selected register");
    check(cpu.step(bus) == 8, "CB BIT register operation takes 8 T-cycles");
    check((cpu.registers().f & steamgb::Cpu::kFlagZero) != 0,
          "CB BIT sets zero when selected bit is clear");

    cpu.registers().set_hl(0xC000);
    bus.memory[0xC000] = 0xFF;
    check(cpu.step(bus) == 12, "INC (HL) takes 12 T-cycles");
    check(bus.memory[0xC000] == 0, "INC (HL) writes the incremented value");
}

void test_cpu_delayed_ei_and_interrupt() {
    TestBus bus;
    bus.memory[0x0100] = 0xFB; // EI
    bus.memory[0x0101] = 0x00; // NOP
    bus.memory[0xFFFF] = 0x01; // VBlank interrupt enabled
    bus.memory[0xFF0F] = 0x01; // VBlank interrupt requested
    steamgb::Cpu cpu;
    cpu.reset_dmg();

    check(cpu.step(bus) == 4, "EI takes 4 T-cycles");
    check(!cpu.interrupt_master_enabled(), "EI is delayed by one instruction");
    check(cpu.step(bus) == 4, "instruction after EI executes");
    check(cpu.interrupt_master_enabled(), "IME enables after the next instruction");
    check(cpu.step(bus) == 20, "interrupt entry takes 20 T-cycles");
    check(cpu.registers().pc == 0x0040, "VBlank interrupt jumps to its vector");
    check(bus.memory[0xFF0F] == 0, "serviced interrupt request is cleared");
    check(bus.memory[0xFFFC] == 0x02 && bus.memory[0xFFFD] == 0x01,
          "interrupt pushes the return address");
}

} // namespace

int main() {
    test_rom_only_load_and_reads();
    test_mbc1_banking_and_ram();
    test_rejects_short_rom();
    test_cpu_arithmetic_and_timing();
    test_cpu_conditional_relative_jump();
    test_cpu_cb_and_memory_operations();
    test_cpu_delayed_ei_and_interrupt();
    return failures == 0 ? 0 : 1;
}
