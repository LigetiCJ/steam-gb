// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>

namespace {

constexpr std::uint64_t kDefaultCycleLimit = 1'000'000'000;
constexpr std::uint8_t kBlarggRunning = 0x80;

std::optional<std::uint8_t> blargg_memory_status(
    steamgb::MemoryBus& bus,
    std::string& text
) {
    if (bus.read8(0xA001) != 0xDE ||
        bus.read8(0xA002) != 0xB0 ||
        bus.read8(0xA003) != 0x61) {
        return std::nullopt;
    }

    const auto status = bus.read8(0xA000);
    if (status == kBlarggRunning || status == 0xFFU) return std::nullopt;
    text.clear();
    for (std::uint16_t offset = 0; offset < 0x1FFCU; ++offset) {
        const auto character = bus.read8(static_cast<std::uint16_t>(0xA004U + offset));
        if (character == 0 || character == 0xFFU) {
            break;
        }
        text.push_back(static_cast<char>(character));
    }
    return status;
}

bool parse_cycle_limit(const char* text, std::uint64_t& cycle_limit) {
    const std::string input(text);
    const auto [end, error] =
        std::from_chars(input.data(), input.data() + input.size(), cycle_limit);
    return error == std::errc{} && end == input.data() + input.size() &&
           cycle_limit != 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 5) {
        std::cerr << "Usage: steamgb-serial-rom-runner <test.gb> [cycle-limit] "
                     "[--model dmg|cgb]\n";
        return 2;
    }

    std::uint64_t cycle_limit = kDefaultCycleLimit;
    auto model = steamgb::Model::dmg;
    int argument = 2;
    if (argument < argc && std::string(argv[argument]) != "--model" &&
        !parse_cycle_limit(argv[argument++], cycle_limit)) {
        std::cerr << "Cycle limit must be a positive integer.\n";
        return 2;
    }
    if (argument < argc) {
        if (argument + 2 != argc || std::string(argv[argument]) != "--model" ||
            (std::string(argv[argument + 1]) != "dmg" &&
             std::string(argv[argument + 1]) != "cgb")) {
            std::cerr << "Model must be selected as --model dmg|cgb.\n";
            return 2;
        }
        model = std::string(argv[argument + 1]) == "cgb"
            ? steamgb::Model::cgb : steamgb::Model::dmg;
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
        return 4;
    }

    const bool compatibility = model == steamgb::Model::cgb &&
                               (cartridge.header().cgb_flag & 0x80U) == 0;
    steamgb::MemoryBus bus(cartridge, model, compatibility);
    steamgb::Cpu cpu;
    if (compatibility) cpu.reset_cgb_compatibility(cartridge.cgb_compatibility_title_checksum());
    else if (model == steamgb::Model::cgb) cpu.reset_cgb();
    else cpu.reset_dmg();
    std::uint64_t elapsed_cycles = 0;
    std::string serial_text;
    std::string blargg_text;

    while (elapsed_cycles < cycle_limit) {
        elapsed_cycles += cpu.step(bus);
        const auto bytes = bus.take_serial_output();
        for (const auto byte : bytes) {
            const char character = static_cast<char>(byte);
            serial_text.push_back(character);
            std::cout.put(character);
        }
        if (!bytes.empty()) std::cout.flush();

        if (serial_text.find("Passed") != std::string::npos) {
            std::cout << "\nPASS: serial output reported success after "
                      << elapsed_cycles << " T-cycles\n";
            return 0;
        }
        if (serial_text.find("Failed") != std::string::npos ||
            serial_text.find("FAIL") != std::string::npos) {
            std::cout << "\nFAIL: serial output reported failure after "
                      << elapsed_cycles << " T-cycles\n";
            return 1;
        }

        if (const auto status = blargg_memory_status(bus, blargg_text);
            status && *status != kBlarggRunning) {
            std::cout << "\nBlargg result: " << blargg_text
                      << "\nStatus byte: 0x" << std::hex
                      << static_cast<unsigned>(*status) << std::dec
                      << " after " << elapsed_cycles << " T-cycles\n";
            return *status == 0 ? 0 : 1;
        }
    }

    const auto& registers = cpu.registers();
    std::cout << "\nTIMEOUT: no serial pass/fail marker after "
              << elapsed_cycles << " T-cycles"
              << " (PC=0x" << std::hex << std::setw(4) << std::setfill('0')
              << registers.pc << " AF=0x" << std::setw(4) << registers.af()
              << " BC=0x" << std::setw(4) << registers.bc()
              << " DE=0x" << std::setw(4) << registers.de()
              << " HL=0x" << std::setw(4) << registers.hl()
              << " SP=0x" << std::setw(4) << registers.sp
              << " IF=0x" << static_cast<unsigned>(bus.read8(0xFF0F))
              << " IE=0x" << static_cast<unsigned>(bus.read8(0xFFFF))
              << " next=["
              << static_cast<unsigned>(bus.read8(registers.pc)) << ' '
              << static_cast<unsigned>(bus.read8(
                     static_cast<std::uint16_t>(registers.pc + 1U))) << ' '
              << static_cast<unsigned>(bus.read8(
                     static_cast<std::uint16_t>(registers.pc + 2U)))
              << "] halted=" << std::boolalpha << cpu.halted()
              << " locked=" << cpu.locked()
              << std::dec << ")\n";
    return 3;
}
