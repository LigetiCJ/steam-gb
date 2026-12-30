// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>

namespace steamgb::test {

// Original 32 KiB development ROM. It initializes WRAM, identifies the
// post-boot model via A, exercises CGB WRAM bank switching, and waits for A.
inline bool write_steamworks_test_rom(const std::filesystem::path& output_path) {
    std::error_code error;
    if (std::filesystem::exists(output_path, error) || error) return false;

    std::array<std::uint8_t, 0x8000> rom{};
    constexpr std::array<std::uint8_t, 4> entry{0x00, 0xC3, 0x50, 0x01}; // NOP; JP $0150
    std::copy(entry.begin(), entry.end(), rom.begin() + 0x100);
    constexpr std::string_view title = "STEAMGB SMOKE";
    std::copy(title.begin(), title.end(), rom.begin() + 0x134);
    rom[0x143] = 0x80; // Dual-mode cartridge; ROM-only, no battery RAM.
    constexpr std::uint8_t initialize[]{
        0x47,                         // LD B,A
        0xAF,                         // XOR A
        0xEA, 0x00, 0xC0,             // LD [$C000],A ; award marker
        0xEA, 0x02, 0xC0,             // LD [$C002],A ; ready marker
        0x78, 0xFE, 0x11,             // LD A,B ; CP $11
        0xCA, 0x80, 0x01,             // JP Z,$0180
        0xC3, 0xB0, 0x01,             // JP $01B0
    };
    constexpr std::uint8_t cgb[]{
        0x3E, 0xC1, 0xEA, 0x01, 0xC0, // LD [$C001],$C1 via A
        0x3E, 0x02, 0xE0, 0x70,       // Select WRAM bank 2
        0x3E, 0x42, 0xEA, 0x00, 0xD0, // LD [$D000],$42 via A
        0x3E, 0x03, 0xE0, 0x70,       // Select WRAM bank 3
        0x3E, 0x19, 0xEA, 0x00, 0xD0, // LD [$D000],$19 via A
        0x3E, 0x02, 0xE0, 0x70,       // Restore bank 2
        0xC3, 0xC0, 0x01,             // JP $01C0
    };
    constexpr std::uint8_t dmg[]{
        0x3E, 0xD1, 0xEA, 0x01, 0xC0, // LD [$C001],$D1 via A
        0x3E, 0x42, 0xEA, 0x00, 0xD0, // LD [$D000],$42 via A
        0xC3, 0xC0, 0x01,             // JP $01C0
    };
    constexpr std::uint8_t input_loop[]{
        0x3E, 0x10, 0xE0, 0x00,       // Select JOYP buttons
        0x3E, 0x01, 0xEA, 0x02, 0xC0, // LD [$C002],$01 via A
        0xF0, 0x00, 0xE6, 0x01,       // $01C9: LDH A,[$FF00]; AND 1
        0x20, 0xFA,                   // JR NZ,$01C9 ; wait for press
        0x3E, 0xA5, 0xEA, 0x00, 0xC0, // LD [$C000],$A5 via A
        0xF0, 0x00, 0xE6, 0x01,       // $01D4: LDH A,[$FF00]; AND 1
        0x28, 0xFA,                   // JR Z,$01D4 ; wait for release
        0xAF, 0xEA, 0x00, 0xC0,       // Clear the award marker
        0xC3, 0xC9, 0x01,             // JP $01C9
    };
    std::copy(std::begin(initialize), std::end(initialize), rom.begin() + 0x150);
    std::copy(std::begin(cgb), std::end(cgb), rom.begin() + 0x180);
    std::copy(std::begin(dmg), std::end(dmg), rom.begin() + 0x1B0);
    std::copy(std::begin(input_loop), std::end(input_loop), rom.begin() + 0x1C0);
    for (std::size_t i = 0x134; i <= 0x14C; ++i) {
        rom[0x14D] = static_cast<std::uint8_t>(rom[0x14D] - rom[i] - 1U);
    }
    std::uint16_t global_checksum = 0;
    for (auto byte : rom) global_checksum = static_cast<std::uint16_t>(global_checksum + byte);
    rom[0x14E] = static_cast<std::uint8_t>(global_checksum >> 8U);
    rom[0x14F] = static_cast<std::uint8_t>(global_checksum);

    std::ofstream output(output_path, std::ios::binary | std::ios::out);
    output.write(reinterpret_cast<const char*>(rom.data()),
                 static_cast<std::streamsize>(rom.size()));
    output.close();
    return static_cast<bool>(output);
}

} // namespace steamgb::test
