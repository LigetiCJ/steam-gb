// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void check(bool condition, const char* message, int& failures) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::filesystem::path make_two_bank_mbc5_rom() {
    std::vector<std::uint8_t> rom(2U * 0x4000U, 0);
    rom[0x4000] = 1;
    rom[0x147] = 0x19; // MBC5, no RAM
    rom[0x148] = 0x00; // 32 KiB
    rom[0x149] = 0x00;

    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(
            checksum - rom[address] - 1U
        );
    }
    rom[0x14D] = checksum;

    const auto path = std::filesystem::temp_directory_path() /
        "steamgb-mooneye-mbc5-power-on.gb";
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

} // namespace

int main() {
    int failures = 0;
    const auto path = make_two_bank_mbc5_rom();
    steamgb::Cartridge cartridge;
    std::string error;

    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        std::cerr << "FAIL: unable to load generated MBC5 ROM: "
                  << error << '\n';
        ++failures;
    } else {
        check(cartridge.read(0x0000) == 0,
              "MBC5 fixed window starts on ROM bank zero", failures);
        check(cartridge.read(0x4000) == 1,
              "MBC5 switchable window powers up on ROM bank one", failures);

        cartridge.write(0x2000, 0);
        check(cartridge.read(0x4000) == 0,
              "MBC5 can explicitly select ROM bank zero", failures);
    }

    std::filesystem::remove(path);
    if (failures != 0) {
        std::cerr << failures << " MBC5 test(s) failed\n";
        return 1;
    }
    std::cout << "All MBC5 power-on tests passed\n";
    return 0;
}
