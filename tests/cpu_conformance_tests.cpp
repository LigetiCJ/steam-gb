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

void enable_ime(steamgb::Cpu& cpu, TinyCpuBus& bus) {
    bus.memory[0x0100] = 0xFB; // EI
    bus.memory[0x0101] = 0x00; // NOP
    check(cpu.step(bus) == 4, "EI takes 4 T-cycles before IE-push test");
    check(cpu.step(bus) == 4, "NOP applies delayed EI before IE-push test");
    check(cpu.interrupt_master_enabled(), "IME is enabled for IE-push test");
}

void test_ei_halt_pending_interrupt_returns_to_halt() {
    TinyCpuBus bus;
    bus.memory[0x0100] = 0xFB; // EI
    bus.memory[0x0101] = 0x76; // HALT
    bus.memory[0x0102] = 0x00; // Must not be the interrupt return address
    bus.memory[0x0040] = 0xD9; // RETI
    bus.memory[0xFFFF] = 0x01; // IE: VBlank enabled
    bus.memory[0xFF0F] = 0x01; // IF: VBlank requested

    steamgb::Cpu cpu;
    cpu.reset_dmg();

    check(cpu.step(bus) == 4, "EI takes 4 T-cycles");
    check(!cpu.interrupt_master_enabled(), "EI does not enable IME immediately");
    check(cpu.step(bus) == 4, "HALT after EI takes 4 T-cycles");
    check(cpu.interrupt_master_enabled(),
          "the delayed EI enables IME after HALT");

    check(cpu.step(bus) == 20, "pending interrupt entry takes 20 T-cycles");
    check(cpu.registers().pc == 0x0040, "interrupt enters the VBlank vector");
    check(cpu.registers().sp == 0xFFFC, "interrupt pushes a two-byte return PC");
    check(bus.memory[0xFFFC] == 0x01 && bus.memory[0xFFFD] == 0x01,
          "interrupt return PC points at the HALT opcode");

    check(cpu.step(bus) == 16, "RETI takes 16 T-cycles");
    check(cpu.registers().pc == 0x0101,
          "RETI returns to the HALT opcode without a stale halt bug");
    check(cpu.step(bus) == 4, "returned-to HALT executes normally");
    check(cpu.halted(), "returned-to HALT waits after the request was acknowledged");
    check(cpu.registers().pc == 0x0102,
          "normal HALT advances PC past its opcode");
}

void test_interrupt_canceled_when_high_push_clears_ie_request() {
    TinyCpuBus bus;
    steamgb::Cpu cpu;
    cpu.reset_dmg();
    enable_ime(cpu, bus);

    cpu.registers().pc = 0x0200;
    cpu.registers().sp = 0x0000;
    bus.memory[0xFFFF] = 0x04; // IE: timer
    bus.memory[0xFF0F] = 0x04; // IF: timer

    check(cpu.step(bus) == 20, "canceled interrupt entry still takes 20 T-cycles");
    check(bus.memory[0xFFFF] == 0x02,
          "interrupt high-byte push writes 0x02 to IE");
    check(cpu.registers().pc == 0x0000,
          "clearing the pending IE bit during high push cancels dispatch");
    check(bus.memory[0xFF0F] == 0x04,
          "canceled dispatch leaves the IF request unacknowledged");
    check(!cpu.interrupt_master_enabled(),
          "canceled dispatch still clears IME");
    check(cpu.registers().sp == 0xFFFE && bus.memory[0xFFFE] == 0x00,
          "canceled dispatch completes both stack writes");
}

void test_interrupt_priority_reselected_after_high_push() {
    TinyCpuBus bus;
    steamgb::Cpu cpu;
    cpu.reset_dmg();
    enable_ime(cpu, bus);

    cpu.registers().pc = 0x0200;
    cpu.registers().sp = 0x0000;
    bus.memory[0xFFFF] = 0x03; // IE: VBlank and STAT
    bus.memory[0xFF0F] = 0x03; // IF: VBlank and STAT

    check(cpu.step(bus) == 20, "reselected interrupt entry takes 20 T-cycles");
    check(cpu.registers().pc == 0x0048,
          "high-byte IE write changes dispatch from VBlank to STAT");
    check(bus.memory[0xFF0F] == 0x01,
          "reselected STAT dispatch acknowledges STAT and leaves VBlank pending");
}

void test_interrupt_not_canceled_by_low_push_ie_write() {
    TinyCpuBus bus;
    steamgb::Cpu cpu;
    cpu.reset_dmg();
    enable_ime(cpu, bus);

    cpu.registers().pc = 0x0235;
    cpu.registers().sp = 0x0001;
    bus.memory[0xFFFF] = 0x08; // IE: serial
    bus.memory[0xFF0F] = 0x08; // IF: serial

    check(cpu.step(bus) == 20, "low-byte IE-write interrupt entry takes 20 T-cycles");
    check(bus.memory[0xFFFF] == 0x35,
          "interrupt low-byte push writes 0x35 to IE");
    check(cpu.registers().pc == 0x0058,
          "low-byte IE write does not cancel the already selected interrupt");
    check(bus.memory[0xFF0F] == 0,
          "serial request is acknowledged after the low-byte IE write");
}

} // namespace

int main() {
    test_ei_halt_pending_interrupt_returns_to_halt();
    test_interrupt_canceled_when_high_push_clears_ie_request();
    test_interrupt_priority_reselected_after_high_push();
    test_interrupt_not_canceled_by_low_push_ie_write();
    return failures == 0 ? 0 : 1;
}
