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
    steamgb::Model model,
    steamgb::CgbRevision cgb_revision,
    std::uint64_t cycle_limit,
    std::uint64_t& elapsed_cycles,
    steamgb::CpuRegisters& result_registers,
    std::uint16_t& last_pc,
    std::uint8_t& last_opcode
) {
    const bool cgb_compatibility_mode = model == steamgb::Model::cgb &&
        (cartridge.header().cgb_flag & 0x80U) == 0;
    steamgb::MemoryBus bus(
        cartridge, model, cgb_compatibility_mode, cgb_revision);
    steamgb::Cpu cpu;
    if (model != steamgb::Model::cgb) {
        cpu.reset_dmg();
    } else if (cgb_compatibility_mode) {
        std::uint8_t initial_b = 0;
        const auto old_licensee = cartridge.read(0x014BU);
        const bool title_checksum_is_used =
            old_licensee == 0x01U ||
            (old_licensee == 0x33U &&
             cartridge.read(0x0144U) == static_cast<std::uint8_t>('0') &&
             cartridge.read(0x0145U) == static_cast<std::uint8_t>('1'));
        if (title_checksum_is_used) {
            for (std::uint16_t address = 0x0134U; address <= 0x0143U; ++address) {
                initial_b = static_cast<std::uint8_t>(
                    initial_b + cartridge.read(address)
                );
            }
        }
        cpu.reset_cgb_compatibility(initial_b);
    } else {
        cpu.reset_cgb();
    }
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
    if (argc < 2) {
        std::cerr << "Usage: steamgb-mooneye-runner <test.gb> [cycle-limit] "
                     "[--model dmg|cgb] "
                     "[--cgb-revision cgb0|cgbABCDE]\n";
        return 2;
    }

    std::uint64_t cycle_limit = kDefaultCycleLimit;
    auto model = steamgb::Model::dmg;
    auto cgb_revision = steamgb::CgbRevision::cgb_abcde;
    bool cycle_limit_seen = false;
    bool model_seen = false;
    bool cgb_revision_seen = false;
    for (int argument = 2; argument < argc;) {
        const std::string option(argv[argument++]);
        if (option == "--model") {
            if (model_seen || argument >= argc ||
                (std::string(argv[argument]) != "dmg" &&
                 std::string(argv[argument]) != "cgb")) {
                std::cerr << "Model must be selected as --model dmg|cgb.\n";
                return 2;
            }
            model = std::string(argv[argument++]) == "cgb"
                ? steamgb::Model::cgb : steamgb::Model::dmg;
            model_seen = true;
            continue;
        }
        if (option == "--cgb-revision") {
            if (cgb_revision_seen || argument >= argc) {
                std::cerr << "CGB revision must be selected as "
                             "--cgb-revision cgb0|cgbABCDE.\n";
                return 2;
            }
            const std::string revision(argv[argument++]);
            if (revision == "cgb0") {
                cgb_revision = steamgb::CgbRevision::cgb0;
            } else if (revision == "cgbABCDE") {
                cgb_revision = steamgb::CgbRevision::cgb_abcde;
            } else {
                std::cerr << "CGB revision must be selected as "
                             "--cgb-revision cgb0|cgbABCDE.\n";
                return 2;
            }
            cgb_revision_seen = true;
            continue;
        }
        if (option.starts_with("--") || cycle_limit_seen) {
            std::cerr << "Unexpected argument: " << option << '\n';
            return 2;
        }
        bool valid = false;
        cycle_limit = parse_cycle_limit(option.c_str(), valid);
        if (!valid) {
            std::cerr << "Cycle limit must be a positive integer.\n";
            return 2;
        }
        cycle_limit_seen = true;
    }
    if (cgb_revision_seen && model != steamgb::Model::cgb) {
        std::cerr << "--cgb-revision requires --model cgb.\n";
        return 2;
    }

    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(argv[1], cartridge, error)) {
        std::cerr << "Unable to load test ROM: " << error << '\n';
        return 2;
    }
    if (model == steamgb::Model::dmg &&
        (cartridge.header().cgb_flag & 0xC0U) == 0xC0U) {
        std::cerr << "UNSUPPORTED: CGB-only ROM; select --model cgb.\n";
        return 2;
    }

    std::uint64_t elapsed_cycles = 0;
    steamgb::CpuRegisters registers{};
    std::uint16_t last_pc = 0;
    std::uint8_t last_opcode = 0;
    const auto result = run_rom(
        cartridge, model, cgb_revision, cycle_limit, elapsed_cycles,
        registers, last_pc, last_opcode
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
