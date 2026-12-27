#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>

namespace {

// Development handoffs only: SGB still uses the DMG core, AGB the CGB core.
enum class Profile { dmg, dmg0, mgb, sgb, sgb2, cgb, agb };

constexpr auto kProfiles = std::to_array<std::pair<std::string_view, Profile>>({
    {"dmg", Profile::dmg}, {"dmg0", Profile::dmg0}, {"mgb", Profile::mgb},
    {"sgb", Profile::sgb}, {"sgb2", Profile::sgb2}, {"cgb", Profile::cgb},
    {"agb", Profile::agb},
});

steamgb::Model core_model(Profile profile) {
    return profile == Profile::cgb || profile == Profile::agb
        ? steamgb::Model::cgb : steamgb::Model::dmg;
}

void seed_sgb(steamgb::MemoryBus& bus) {
    // ISSOtm/gb-bootroms src/sgb.asm: six packets remain at $C000.
    // Each includes an additive checksum; the last is zero-padded.
    unsigned ones = 0;
    std::uint16_t source = 0x0104;
    std::uint16_t destination = 0xC000;
    for (unsigned i = 0; i < 6; ++i) {
        std::array<std::uint8_t, 16> packet{};
        packet[0] = static_cast<std::uint8_t>(0xF1 + 2 * i);
        for (std::size_t j = 2; j < packet.size() && source <= 0x014F; ++j) {
            packet[j] = bus.read8(source++);
            packet[1] = static_cast<std::uint8_t>(packet[1] + packet[j]);
        }
        for (const auto byte : packet) {
            bus.write8(destination++, byte);
            ones += std::popcount(byte);
        }
    }

    // SendData saves one M-cycle per set bit. Wait4Frames polls LY every
    // eight M-cycles, so only the phase modulo eight survives. From LCD
    // enable to the last LY sample: 5 setup + 6*2713 send + 18*1036
    // intra-packet waits + 5*1045 inter-packet waits + 2 fetch cycles,
    // less 144*114 + 23*17556 to reach the 24th VBlank, is 2 mod 8.
    // Mooneye boot_div-S (325 ones) and boot_div2-S (329) see $D9 after
    // 40 and 44 M-cycles: $D860 and $D850 at entry, respectively.
    const auto phase = (2U - ones) & 7U;
    // From the successful LY read through the final delay and unmap:
    // 1063 M-cycles minus the two fetch cycles preceding that read.
    bus.seed_post_boot_timing(
        static_cast<std::uint16_t>(0xD84C + 4 * phase),
        4 + 144 * 456 + 4 * (1061 + phase)
    );
    bus.write8(0xFF00, 0x30);
    // The SGB boot ROM configures CH1 without triggering it (NR52=$F0).
    bus.write8(0xFF12, 0);
    bus.write8(0xFF12, 0xF3);
    bus.write8(0xFF13, 0xC1);
    bus.write8(0xFF14, 0x07);
}

// Register values and flag dependencies: Pan Docs, Power-Up Sequence.
void apply_profile(Profile profile, steamgb::CpuRegisters& r, steamgb::MemoryBus& bus) {
    switch (profile) {
    case Profile::dmg0:
        r.set_af(0x0100);
        r.set_bc(0xFF13);
        r.set_de(0x00C1);
        r.set_hl(0x8403);
        // boot_div-dmg0: $19 after 52 M-cycles. Approximate the dot
        // within LY=$91 from DelayFrames and boot_hwio-dmg0.
        bus.seed_post_boot_timing(0x1830, 4 + 145 * 456 + 232);
        break;
    case Profile::mgb:
        r.a = 0xFF;
        r.f = bus.read8(0x014D) == 0 ? 0x80 : 0xB0;
        break;
    case Profile::sgb:
    case Profile::sgb2:
        r.set_af(profile == Profile::sgb ? 0x0100 : 0xFF00);
        r.set_bc(0x0014);
        r.set_de(0);
        r.set_hl(0xC060);
        seed_sgb(bus);
        break;
    case Profile::agb:
        // The AGB boot ROM ends with INC B (carry already clear).
        ++r.b;
        r.f = (r.b == 0 ? steamgb::Cpu::kFlagZero : 0) |
              ((r.b & 0x0F) == 0 ? steamgb::Cpu::kFlagHalfCarry : 0);
        // As for CGB, a representative no-input phase; boot_div-A
        // samples $27 after 33 M-cycles on the compatibility path.
        bus.seed_post_boot_timing(0x267C);
        break;
    case Profile::dmg:
    case Profile::cgb:
        break;
    }
}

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
    Profile profile,
    steamgb::CgbRevision cgb_revision,
    std::uint64_t cycle_limit,
    std::uint64_t& elapsed_cycles,
    steamgb::CpuRegisters& result_registers,
    std::uint16_t& last_pc,
    std::uint8_t& last_opcode
) {
    const auto model = core_model(profile);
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
    apply_profile(profile, cpu.registers(), bus);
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
                     "[--model dmg|dmg0|mgb|sgb|sgb2|cgb|agb] "
                     "[--cgb-revision cgb0|cgbABCDE]\n";
        return 2;
    }

    std::uint64_t cycle_limit = kDefaultCycleLimit;
    auto profile = Profile::dmg;
    auto cgb_revision = steamgb::CgbRevision::cgb_abcde;
    bool cycle_limit_seen = false;
    bool model_seen = false;
    bool cgb_revision_seen = false;
    for (int argument = 2; argument < argc;) {
        const std::string option(argv[argument++]);
        if (option == "--model") {
            if (model_seen || argument >= argc) {
                std::cerr << "Specify --model once with a hardware profile.\n";
                return 2;
            }
            const std::string_view name(argv[argument++]);
            for (const auto& [label, candidate] : kProfiles) {
                if (name == label) {
                    profile = candidate;
                    model_seen = true;
                    break;
                }
            }
            if (!model_seen) {
                std::cerr << "Unknown hardware profile: " << name << '\n';
                return 2;
            }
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
    if (cgb_revision_seen && profile != Profile::cgb) {
        std::cerr << "--cgb-revision requires --model cgb.\n";
        return 2;
    }

    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(argv[1], cartridge, error)) {
        std::cerr << "Unable to load test ROM: " << error << '\n';
        return 2;
    }
    if (core_model(profile) == steamgb::Model::dmg &&
        (cartridge.header().cgb_flag & 0xC0U) == 0xC0U) {
        std::cerr << "UNSUPPORTED: CGB-only ROM; select --model cgb.\n";
        return 2;
    }

    std::uint64_t elapsed_cycles = 0;
    steamgb::CpuRegisters registers{};
    std::uint16_t last_pc = 0;
    std::uint8_t last_opcode = 0;
    const auto result = run_rom(
        cartridge, profile, cgb_revision, cycle_limit, elapsed_cycles,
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
