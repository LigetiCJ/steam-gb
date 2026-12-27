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

} // namespace

int main() {
    test_ei_halt_pending_interrupt_returns_to_halt();
    return failures == 0 ? 0 : 1;
}
