#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>

namespace {

constexpr std::uint64_t kDefaultCycleLimit = 50'000'000;
constexpr std::array<std::uint8_t, 6> kPassSignature{3, 5, 8, 13, 21, 34};
constexpr std::array<std::uint8_t, 6> kFailSignature{
    0x42, 0x42, 0x42, 0x42, 0x42, 0x42
};

enum class Result {
    pass,
    fail,
    timeout,
    locked,
};

std::array<std::uint8_t, 6> signature(const steamgb::CpuRegisters& registers) {
    return {
        registers.b, registers.c, registers.d,
        registers.e, registers.h, registers.l,
    };
}

std::uint64_t parse_cycle_limit(const char* text, bool& valid) {
    std::uint64_t value = 0;
    const std::string input(text);
    const auto [end, error] =
        std::from_chars(input.data(), input.data() + input.size(), value);
    valid = error == std::errc{} && end == input.data() + input.size() && value != 0;
    return value;
}

Result run_rom(
    steamgb::Cartridge& cartridge,
    std::uint64_t cycle_limit,
    std::uint64_t& elapsed_cycles,
    steamgb::CpuRegisters& result_registers,
    std::uint16_t& last_pc,
    std::uint8_t& last_opcode
) {
    steamgb::MemoryBus bus(cartridge);
    steamgb::Cpu cpu;
    cpu.reset_dmg();
    elapsed_cycles = 0;

    while (elapsed_cycles < cycle_limit) {
        const auto& registers = cpu.registers();
        last_pc = registers.pc;
        last_opcode = bus.read8(last_pc);
        if (last_opcode == 0x40U) { // LD B,B: Mooneye breakpoint marker.
            const auto current = signature(registers);
            if (current == kPassSignature) {
                result_registers = registers;
                return Result::pass;
            }
            if (current == kFailSignature) {
                result_registers = registers;
                std::cerr << "PPU diagnostic: SCX="
                          << std::hex
                          << static_cast<unsigned>(bus.read8(0xFF43))
                          << " LY=" << static_cast<unsigned>(bus.read8(0xFF44))
                          << " STAT=" << static_cast<unsigned>(bus.read8(0xFF41))
                          << std::dec << '\n';
                std::cerr << "HRAM FF80-FF9F:";
                for (std::uint16_t address = 0xFF80U;
                     address <= 0xFF9FU; ++address) {
                    if (((address - 0xFF80U) % 8U) == 0U) {
                        std::cerr << '\n' << std::hex << address << ':';
                    }
                    std::cerr << ' ' << std::hex
                              << static_cast<unsigned>(bus.read8(address));
                }
                std::cerr << std::dec << '\n';
                return Result::fail;
            }
        }

        elapsed_cycles += cpu.step(bus);
        if (cpu.locked()) {
            result_registers = cpu.registers();
            return Result::locked;
        }
    }
    result_registers = cpu.registers();
    return Result::timeout;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::cerr << "Usage: steamgb-mooneye-runner <test.gb> [cycle-limit]\n";
        return 2;
    }

    std::uint64_t cycle_limit = kDefaultCycleLimit;
    if (argc == 3) {
        bool valid = false;
        cycle_limit = parse_cycle_limit(argv[2], valid);
        if (!valid) {
            std::cerr << "Cycle limit must be a positive integer.\n";
            return 2;
        }
    }

    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(argv[1], cartridge, error)) {
        std::cerr << "Unable to load test ROM: " << error << '\n';
        return 2;
    }
    if ((cartridge.header().cgb_flag & 0xC0U) == 0xC0U) {
        std::cerr << "This runner currently tests the DMG CPU path; ROM header "
                     "marks this image CGB-only.\n";
        return 2;
    }

    std::uint64_t elapsed_cycles = 0;
    steamgb::CpuRegisters registers{};
    std::uint16_t last_pc = 0;
    std::uint8_t last_opcode = 0;
    const auto result = run_rom(
        cartridge, cycle_limit, elapsed_cycles, registers, last_pc, last_opcode
    );
    const char* result_name =
        result == Result::pass ? "PASS" :
        result == Result::fail ? "FAIL" :
        result == Result::locked ? "LOCKED" : "TIMEOUT";
    std::cout << result_name << ": " << std::filesystem::path(argv[1]).filename().string()
              << " after " << elapsed_cycles << " T-cycles"
              << " (PC=0x" << std::hex << registers.pc << std::dec << ')'
              << " last-op=0x" << std::hex
              << static_cast<unsigned>(last_opcode) << " at PC=0x"
              << last_pc << std::dec
              << " (B,C,D,E,H,L="
              << static_cast<unsigned>(registers.b) << ','
              << static_cast<unsigned>(registers.c) << ','
              << static_cast<unsigned>(registers.d) << ','
              << static_cast<unsigned>(registers.e) << ','
              << static_cast<unsigned>(registers.h) << ','
              << static_cast<unsigned>(registers.l) << ")\n";

    switch (result) {
    case Result::pass: return 0;
    case Result::fail: return 1;
    case Result::timeout:
    case Result::locked: return 3;
    }
    return 3;
}
