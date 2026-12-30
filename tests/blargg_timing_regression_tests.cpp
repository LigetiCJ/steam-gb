// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cpu.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

class TestBus final : public steamgb::CpuBus {
public:
    std::uint8_t read8(std::uint16_t address) override {
        events.push_back('R');
        return memory_[address];
    }

    void write8(std::uint16_t address, std::uint8_t value) override {
        events.push_back('W');
        memory_[address] = value;
    }

    void tick(std::uint32_t t_cycles) override {
        events.push_back('T');
        elapsed_t_cycles += t_cycles;
    }

    std::array<std::uint8_t, 0x10000> memory_{};
    std::uint64_t elapsed_t_cycles{};
    std::vector<char> events;
};

bool run_case(
    const char* name,
    const std::array<std::uint8_t, 3>& instruction,
    std::uint32_t expected_t_cycles
) {
    TestBus bus;
    bus.memory_[0x0100] = instruction[0];
    bus.memory_[0x0101] = instruction[1];
    bus.memory_[0x0102] = instruction[2];
    steamgb::Cpu cpu;
    cpu.reset_dmg();

    const auto actual = cpu.step(bus);
    bool legacy_access_order = bus.events.size() >= 2U &&
                               bus.events[0] == 'R' && bus.events[1] == 'R';
    std::uint32_t observed_ticks = 0;
    for (std::size_t index = 2; legacy_access_order && index < bus.events.size();) {
        if (bus.events[index] == 'T') {
            ++observed_ticks;
            legacy_access_order = index + 1U == bus.events.size();
            ++index;
            continue;
        }
        legacy_access_order = index + 1U < bus.events.size() &&
                              bus.events[index + 1U] == 'T';
        if (legacy_access_order) {
            ++observed_ticks;
            index += 2U;
        }
    }
    if (actual == expected_t_cycles && bus.elapsed_t_cycles == expected_t_cycles &&
        legacy_access_order && observed_ticks == expected_t_cycles / 4U) {
        return true;
    }

    std::cerr << "FAIL: " << name << " took " << actual
              << " T-cycles (bus advanced " << bus.elapsed_t_cycles
              << "), expected " << expected_t_cycles
              << " with default access-before-tick ordering\n";
    return false;
}

} // namespace

int main() {
    bool passed = true;
    passed &= run_case("NOP", {0x00, 0x00, 0x00}, 4);
    passed &= run_case("LD BC,d16", {0x01, 0x34, 0x12}, 12);
    passed &= run_case("JP a16", {0xC3, 0x34, 0x12}, 16);
    passed &= run_case("LD (a16),SP", {0x08, 0x34, 0x12}, 20);
    return passed ? 0 : 1;
}
