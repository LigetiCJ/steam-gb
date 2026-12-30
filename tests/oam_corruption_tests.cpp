// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cpu.hpp"
#include "steamgb/ppu.hpp"

#include <array>
#include <cstdint>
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

using Oam = std::array<std::uint8_t, 0xA0>;
using Row = std::array<std::uint16_t, 4>;

std::uint16_t word(const Oam& oam, std::uint8_t row, std::uint8_t index) {
    const auto offset = static_cast<std::size_t>(row) * 8U + index * 2U;
    return static_cast<std::uint16_t>(
        oam[offset] | (static_cast<std::uint16_t>(oam[offset + 1U]) << 8U));
}

void set_word(Oam& oam, std::uint8_t row, std::uint8_t index,
              std::uint16_t value) {
    const auto offset = static_cast<std::size_t>(row) * 8U + index * 2U;
    oam[offset] = static_cast<std::uint8_t>(value);
    oam[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
}

Oam initialized_oam() {
    Oam oam{};
    for (std::uint8_t row = 0; row < 20; ++row) {
        for (std::uint8_t index = 0; index < 4; ++index) {
            set_word(oam, row, index, static_cast<std::uint16_t>(
                0x1531U + static_cast<unsigned>(row) * 0x219U +
                static_cast<unsigned>(index) * 0x731U));
        }
    }
    return oam;
}

steamgb::Ppu make_ppu_in_mode2(const Oam& initial, bool dmg = true) {
    steamgb::Ppu ppu(dmg ? steamgb::Model::dmg : steamgb::Model::cgb);
    (void)ppu.write_register(0xFF40, 0);
    for (std::uint16_t offset = 0; offset < initial.size(); ++offset) {
        ppu.cpu_write_oam(static_cast<std::uint16_t>(0xFE00U + offset),
                          initial[offset]);
    }
    (void)ppu.write_register(0xFF40, 0x80);
    // LCD startup starts at dot 2. 454 dots later line 1 begins in mode 2.
    (void)ppu.tick(454);
    return ppu;
}

Oam read_oam_after_lcd_off(steamgb::Ppu& ppu) {
    (void)ppu.write_register(0xFF40, 0);
    Oam result{};
    for (std::uint16_t offset = 0; offset < result.size(); ++offset) {
        result[offset] = ppu.cpu_read_oam(
            static_cast<std::uint16_t>(0xFE00U + offset));
    }
    return result;
}

void test_write_corruption() {
    const auto original = initialized_oam();
    auto ppu = make_ppu_in_mode2(original);
    (void)ppu.tick(16); // Row 4 is being scanned.
    ppu.cpu_oam_bus_access(steamgb::Ppu::OamAccess::write);
    const auto actual = read_oam_after_lcd_off(ppu);

    const auto a = word(original, 4, 0);
    const auto b = word(original, 3, 0);
    const auto c = word(original, 3, 2);
    check(word(actual, 4, 0) == static_cast<std::uint16_t>(
              ((a ^ c) & (b ^ c)) ^ c),
          "write corruption combines the first word of the current and previous rows");
    for (std::uint8_t index = 1; index < 4; ++index) {
        check(word(actual, 4, index) == word(original, 3, index),
              "write corruption copies the previous row's remaining words");
    }
}

void test_read_corruption() {
    const auto original = initialized_oam();
    auto ppu = make_ppu_in_mode2(original);
    (void)ppu.tick(16);
    ppu.cpu_oam_bus_access(steamgb::Ppu::OamAccess::read);
    const auto actual = read_oam_after_lcd_off(ppu);

    const auto a = word(original, 4, 0);
    const auto b = word(original, 3, 0);
    const auto c = word(original, 3, 2);
    check(word(actual, 4, 0) == static_cast<std::uint16_t>(b | (a & c)),
          "read corruption applies the documented first-word expression");
    for (std::uint8_t index = 1; index < 4; ++index) {
        check(word(actual, 4, index) == word(original, 3, index),
              "read corruption copies the previous row's remaining words");
    }
}

void test_read_write_corruption() {
    const auto original = initialized_oam();
    auto ppu = make_ppu_in_mode2(original);
    (void)ppu.tick(20); // Row 5 exercises the additional read/write pattern.
    ppu.cpu_oam_bus_access(steamgb::Ppu::OamAccess::read_write);
    const auto actual = read_oam_after_lcd_off(ppu);

    auto expected = original;
    const auto a = word(original, 3, 0);
    const auto b = word(original, 4, 0);
    const auto c = word(original, 5, 0);
    const auto d = word(original, 4, 2);
    set_word(expected, 4, 0, static_cast<std::uint16_t>(
        (b & (a | c | d)) | (a & c & d)));
    Row previous_row{};
    for (std::uint8_t index = 0; index < 4; ++index) {
        previous_row[index] = word(expected, 4, index);
    }
    for (std::uint8_t index = 0; index < 4; ++index) {
        set_word(expected, 5, index, previous_row[index]);
        set_word(expected, 3, index, previous_row[index]);
    }
    const auto read_a = word(expected, 5, 0);
    const auto read_b = word(expected, 4, 0);
    const auto read_c = word(expected, 4, 2);
    set_word(expected, 5, 0,
             static_cast<std::uint16_t>(read_b | (read_a & read_c)));

    check(actual == expected,
          "read/write corruption applies the special row copies before normal read corruption");
}

void test_boundaries_and_cgb_exclusion() {
    const auto original = initialized_oam();
    auto row_zero = make_ppu_in_mode2(original);
    row_zero.cpu_oam_bus_access(steamgb::Ppu::OamAccess::write);
    check(read_oam_after_lcd_off(row_zero) == original,
          "the first OAM row is not changed by corruption");

    auto cgb = make_ppu_in_mode2(original, false);
    (void)cgb.tick(16);
    cgb.cpu_oam_bus_access(steamgb::Ppu::OamAccess::read_write);
    check(read_oam_after_lcd_off(cgb) == original,
          "CGB hardware does not apply the DMG OAM corruption quirk");
}

class EventBus final : public steamgb::CpuBus {
public:
    std::uint8_t read8(std::uint16_t address) override {
        events.push_back("read");
        return memory[address];
    }
    void write8(std::uint16_t address, std::uint8_t value) override {
        events.push_back("write");
        memory[address] = value;
    }
    void tick(std::uint32_t) override { events.push_back("tick"); }
    void idu16(std::uint16_t address) override {
        idu_addresses.push_back(address);
        events.push_back("idu");
    }

    std::array<std::uint8_t, 0x10000> memory{};
    std::vector<std::string> events;
    std::vector<std::uint16_t> idu_addresses;
};

void test_cpu_idu_hooks() {
    EventBus bus;
    bus.memory[0x0100] = 0x03; // INC BC
    steamgb::Cpu cpu;
    cpu.reset_dmg();
    cpu.registers().set_bc(0xFE00);
    check(cpu.step(bus) == 8, "INC BC retains its normal eight-T-cycle duration");
    check(bus.idu_addresses.size() == 2 &&
              bus.idu_addresses[0] == 0x0100 &&
              bus.idu_addresses[1] == 0xFE00,
          "opcode PC increment and INC rr both report the old 16-bit address");
    check(bus.events.size() >= 7 && bus.events[2] == "idu" &&
              bus.events[3] == "read" && bus.events[4] == "tick" &&
              bus.events[5] == "tick" && bus.events[6] == "idu",
          "INC rr drives its old address at completion of its internal cycle");
}

} // namespace

int main() {
    test_write_corruption();
    test_read_corruption();
    test_read_write_corruption();
    test_boundaries_and_cgb_exclusion();
    test_cpu_idu_hooks();
    return failures == 0 ? 0 : 1;
}
