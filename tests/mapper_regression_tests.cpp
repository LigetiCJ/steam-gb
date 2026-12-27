#include "steamgb/cartridge.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::filesystem::path make_rom(
    const std::string& name,
    std::uint8_t type,
    std::uint8_t rom_size_code,
    std::uint8_t ram_size_code
) {
    const std::size_t bank_count = std::size_t{2} << rom_size_code;
    std::vector<std::uint8_t> rom(bank_count * 0x4000U, 0);
    for (std::size_t bank = 0; bank < bank_count; ++bank) {
        const auto offset = bank * 0x4000U;
        rom[offset] = static_cast<std::uint8_t>(bank & 0xFFU);
        rom[offset + 1U] = static_cast<std::uint8_t>((bank >> 8U) & 0x01U);
    }
    rom[0x147] = type;
    rom[0x148] = rom_size_code;
    rom[0x149] = ram_size_code;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x14D] = checksum;

    const auto path = std::filesystem::temp_directory_path() /
        ("steamgb-" + name + "-mapper-test.gb");
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

bool load_cartridge(
    const std::filesystem::path& path,
    steamgb::Cartridge& cartridge
) {
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        std::cerr << "FAIL: unable to load generated ROM: " << error << '\n';
        ++failures;
        return false;
    }
    return true;
}

void test_mbc2() {
    const auto path = make_rom("mbc2", 0x06, 0x03, 0x00);
    steamgb::Cartridge cartridge;
    if (load_cartridge(path, cartridge)) {
        check(cartridge.header().mapper == steamgb::MapperType::mbc2, "MBC2 mapper detected");
        check(cartridge.header().battery_backed, "MBC2 battery type detected");
        check(cartridge.header().ram_size == 512, "MBC2 reports 512 internal RAM cells");
        check(cartridge.ram().size() == 512, "MBC2 allocates 512 RAM cells");
        check(cartridge.read(0x4000) == 1, "MBC2 starts with ROM bank 1 selected");

        // A8=0 selects RAM enable, irrespective of higher address bits.
        cartridge.write(0x2000, 0x0A);
        check(cartridge.read(0xA000) == 0xFF, "MBC2 RAM powers up with all bits high");
        cartridge.write(0xA000, 0xAB);
        check(cartridge.read(0xA000) == 0xFB, "MBC2 stores only the low RAM nibble");
        check(cartridge.read(0xA200) == 0xFB, "MBC2 RAM aliases every 512 bytes");
        cartridge.write(0xA200, 0x04);
        check(cartridge.read(0xA000) == 0xF4, "MBC2 aliased writes share the same RAM cell");
        check(cartridge.ram()[0] == 0x04, "MBC2 RAM API exposes the stored nibble");

        // A8=1 selects the ROM bank register, including in the lower address half.
        cartridge.write(0x0100, 0x03);
        check(cartridge.read(0x4000) == 3, "MBC2 selects the low four ROM bank bits");
        cartridge.write(0x0100, 0x00);
        check(cartridge.read(0x4000) == 1, "MBC2 remaps ROM bank zero to bank one");
        cartridge.write(0x2000, 0x00);
        cartridge.write(0xA000, 0x01);
        check(cartridge.read(0xA000) == 0xFF, "MBC2 disables RAM access");
        check(cartridge.ram()[0] == 0x04, "disabled MBC2 RAM writes are ignored");
    }
    std::filesystem::remove(path);
}

void test_mbc5_rom_banking() {
    const auto path = make_rom("mbc5-rom", 0x19, 0x08, 0x00);
    steamgb::Cartridge cartridge;
    if (load_cartridge(path, cartridge)) {
        check(cartridge.header().mapper == steamgb::MapperType::mbc5, "MBC5 mapper detected");
        check(cartridge.read(0x4000) == 1 && cartridge.read(0x4001) == 0,
              "MBC5 switchable window powers up on ROM bank one");

        cartridge.write(0x2000, 0x02);
        cartridge.write(0x3000, 0x01);
        check(cartridge.read(0x4000) == 2 && cartridge.read(0x4001) == 1,
              "MBC5 combines low eight and high ROM bank bits");
        cartridge.write(0x2000, 0xFF);
        cartridge.write(0x3000, 0x01);
        check(cartridge.read(0x4000) == 0xFF && cartridge.read(0x4001) == 1,
              "MBC5 can select ROM bank 511");
        cartridge.write(0x3000, 0x00);
        cartridge.write(0x2000, 0x00);
        check(cartridge.read(0x4000) == 0 && cartridge.read(0x4001) == 0,
              "MBC5 can explicitly select bank zero after power-up");
    }
    std::filesystem::remove(path);
}

void test_mbc5_ram_banks() {
    const auto path = make_rom("mbc5-ram", 0x1B, 0x00, 0x03);
    steamgb::Cartridge cartridge;
    if (load_cartridge(path, cartridge)) {
        check(cartridge.header().battery_backed, "MBC5 battery type detected");
        check(cartridge.read(0xA000) == 0xFF, "MBC5 RAM is disabled at power-up");
        cartridge.write(0x0000, 0x0A);
        cartridge.write(0xA000, 0x10);
        cartridge.write(0x4000, 0x01);
        cartridge.write(0xA000, 0x21);
        cartridge.write(0x4000, 0x03);
        cartridge.write(0xA000, 0x43);
        check(cartridge.read(0xA000) == 0x43, "MBC5 selects the requested RAM bank");
        cartridge.write(0x4000, 0x01);
        check(cartridge.read(0xA000) == 0x21, "MBC5 RAM banks retain separate data");
        cartridge.write(0x4000, 0x00);
        check(cartridge.read(0xA000) == 0x10, "MBC5 can select RAM bank zero");
    }
    std::filesystem::remove(path);
}

void test_mbc5_rumble_banking() {
    const auto path = make_rom("mbc5-rumble", 0x1E, 0x00, 0x03);
    steamgb::Cartridge cartridge;
    if (load_cartridge(path, cartridge)) {
        check(!cartridge.rumble_active(), "MBC5 rumble starts inactive");
        cartridge.write(0x0000, 0x0A);
        cartridge.write(0x4000, 0x09);
        check(cartridge.rumble_active(), "MBC5 rumble bit enables rumble");
        cartridge.write(0xA000, 0x19);
        cartridge.write(0x4000, 0x02);
        check(!cartridge.rumble_active(), "MBC5 rumble bit can disable rumble");
        cartridge.write(0xA000, 0x2A);
        cartridge.write(0x4000, 0x0A);
        check(cartridge.read(0xA000) == 0x2A,
              "MBC5 rumble bit is separate from the three RAM-bank bits");
        cartridge.write(0x4000, 0x01);
        check(cartridge.read(0xA000) == 0x19, "MBC5 rumble RAM bank one remains distinct");
        check(cartridge.header().ram_size == 32U * 1024U,
              "MBC5 rumble RAM type exposes declared RAM size");
    }
    std::filesystem::remove(path);
}

void test_unsupported_mapper_diagnostic() {
    const auto path = make_rom("unsupported", 0x0E, 0x00, 0x00);
    steamgb::Cartridge cartridge;
    std::string error;
    check(!steamgb::Cartridge::load(path, cartridge, error),
          "unsupported mapper remains rejected");
    check(error == "Unsupported cartridge mapper/type: 0x0E",
          "unsupported mapper diagnostic is preserved");
    std::filesystem::remove(path);
}

} // namespace

int main() {
    test_mbc2();
    test_mbc5_rom_banking();
    test_mbc5_ram_banks();
    test_mbc5_rumble_banking();
    test_unsupported_mapper_diagnostic();

    if (failures != 0) {
        std::cerr << failures << " mapper regression test(s) failed\n";
        return 1;
    }
    std::cout << "All mapper regression tests passed\n";
    return 0;
}
