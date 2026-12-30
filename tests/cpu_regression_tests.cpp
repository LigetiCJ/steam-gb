// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cpu.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string_view>

namespace {

class TinyCpuBus final : public steamgb::CpuBus {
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

int failures = 0;

void check(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void test_add_hl_preserves_zero_and_computes_12bit_carry() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0x39; // ADD HL, SP

    steamgb::Cpu cpu;
    cpu.reset_dmg();
    cpu.registers().set_hl(0x0FFF);
    cpu.registers().sp = 0x0001;
    cpu.registers().f = steamgb::Cpu::kFlagZero |
                        steamgb::Cpu::kFlagSubtract |
                        steamgb::Cpu::kFlagCarry;

    check(cpu.step(bus) == 8, "ADD HL, SP takes 8 T-cycles");
    check(cpu.registers().hl() == 0x1000,
          "ADD HL, SP stores the 16-bit sum");
    check(cpu.registers().f == (steamgb::Cpu::kFlagZero |
                                steamgb::Cpu::kFlagHalfCarry),
          "ADD HL, SP preserves Z, sets H, and clears N/C");
}

void test_signed_sp_addition_flags_and_timing() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0xE8; // ADD SP, +8
    bus.memory[0x0101] = 0x08;
    bus.memory[0x0102] = 0xF8; // LD HL, SP-8
    bus.memory[0x0103] = 0xF8;

    steamgb::Cpu cpu;
    cpu.reset_dmg();
    cpu.registers().sp = 0xFFF8;
    cpu.registers().f = 0xF0;
    check(cpu.step(bus) == 16, "ADD SP, e8 takes 16 T-cycles");
    check(cpu.registers().sp == 0x0000,
          "ADD SP, e8 sign-extends its displacement and wraps");
    check(cpu.registers().f == (steamgb::Cpu::kFlagHalfCarry |
                                steamgb::Cpu::kFlagCarry),
          "ADD SP, e8 derives H/C from the low nibble and byte");

    cpu.registers().sp = 0xFFF8;
    cpu.registers().f = 0xF0;
    check(cpu.step(bus) == 12, "LD HL, SP+e8 takes 12 T-cycles");
    check(cpu.registers().hl() == 0xFFF0,
          "LD HL, SP+e8 uses the signed displacement");
    check(cpu.registers().f == (steamgb::Cpu::kFlagHalfCarry |
                                steamgb::Cpu::kFlagCarry),
          "LD HL, SP+e8 computes H/C from the low nibble and byte");
}

void test_cb_memory_bit_and_read_modify_write() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0xCB;
    bus.memory[0x0101] = 0x7E; // BIT 7, (HL)
    bus.memory[0x0102] = 0xCB;
    bus.memory[0x0103] = 0x86; // RES 0, (HL)
    bus.memory[0xC000] = 0x01;

    steamgb::Cpu cpu;
    cpu.reset_dmg();
    cpu.registers().set_hl(0xC000);
    cpu.registers().f = steamgb::Cpu::kFlagCarry |
                        steamgb::Cpu::kFlagSubtract;

    check(cpu.step(bus) == 12, "BIT b, (HL) takes 12 T-cycles");
    check(bus.memory[0xC000] == 0x01, "BIT (HL) does not modify memory");
    check(cpu.registers().f == (steamgb::Cpu::kFlagZero |
                                steamgb::Cpu::kFlagHalfCarry |
                                steamgb::Cpu::kFlagCarry),
          "BIT (HL) sets H/Z, preserves C, and clears N");

    const auto flags_before_res = cpu.registers().f;
    check(cpu.step(bus) == 16, "RES b, (HL) takes 16 T-cycles");
    check(bus.memory[0xC000] == 0x00, "RES (HL) clears the selected bit");
    check(cpu.registers().f == flags_before_res,
          "RES (HL) leaves all flags unchanged");
}

void test_pop_af_masks_unused_flag_bits() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0xF1; // POP AF
    bus.memory[0xC000] = 0x2F;
    bus.memory[0xC001] = 0xA5;

    steamgb::Cpu cpu;
    cpu.reset_dmg();
    cpu.registers().sp = 0xC000;

    check(cpu.step(bus) == 12, "POP AF takes 12 T-cycles");
    check(cpu.registers().a == 0xA5, "POP AF restores A");
    check(cpu.registers().f == 0x20,
          "POP AF masks the unused low nibble of F");
    check(cpu.registers().sp == 0xC002, "POP AF advances SP by two");
}

void test_halt_bug_suppresses_one_opcode_pc_increment() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0x76; // HALT
    bus.memory[0x0101] = 0x3E; // LD A, d8
    bus.memory[0x0102] = 0x42;
    bus.memory[0xFFFF] = 0x01; // IE: VBlank enabled
    bus.memory[0xFF0F] = 0x01; // IF: VBlank requested

    steamgb::Cpu cpu;
    cpu.reset_dmg();

    check(cpu.step(bus) == 4, "HALT takes 4 T-cycles");
    check(!cpu.halted(), "HALT with IME clear and a pending interrupt does not halt");
    check(cpu.step(bus) == 8, "the instruction after the HALT bug takes normal time");
    check(cpu.registers().a == 0x3E,
          "HALT bug reuses the opcode byte as the immediate operand");
    check(cpu.registers().pc == 0x0102,
          "HALT bug suppresses exactly one opcode-fetch PC increment");
}

void test_consecutive_ei_enable_ime_after_second_ei() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0xFB; // EI
    bus.memory[0x0101] = 0xFB; // EI is the instruction following the first EI
    bus.memory[0x0102] = 0x00; // NOP
    bus.memory[0xFFFF] = 0x01;
    bus.memory[0xFF0F] = 0x01;

    steamgb::Cpu cpu;
    cpu.reset_dmg();

    check(cpu.step(bus) == 4, "first EI takes 4 T-cycles");
    check(!cpu.interrupt_master_enabled(), "first EI does not enable IME immediately");
    check(cpu.step(bus) == 4, "second EI takes 4 T-cycles");
    // Per the SM83 EI delay, the second EI is the instruction following the
    // first and therefore must complete the first EI's pending enable.
    check(cpu.interrupt_master_enabled(),
          "consecutive EI instructions enable IME after the second EI");
    check(cpu.step(bus) == 20,
          "pending interrupt is serviced immediately after the second EI");
    check(cpu.registers().pc == 0x0040,
          "consecutive EI sequence reaches the enabled interrupt vector");
}

} // namespace

int main() {
    test_add_hl_preserves_zero_and_computes_12bit_carry();
    test_signed_sp_addition_flags_and_timing();
    test_cb_memory_bit_and_read_modify_write();
    test_pop_af_masks_unused_flag_bits();
    test_halt_bug_suppresses_one_opcode_pc_increment();
    test_consecutive_ei_enable_ime_after_second_ei();
    return failures == 0 ? 0 : 1;
}
