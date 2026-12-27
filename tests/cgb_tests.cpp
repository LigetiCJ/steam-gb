#include "steamgb/memory_bus.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::filesystem::path make_rom() {
    const auto path = std::filesystem::temp_directory_path() /
                      "steamgb-cgb-test.gb";
    std::vector<std::uint8_t> rom(0x8000U, 0);
    rom[0x147] = 0;
    rom[0x148] = 0;
    rom[0x149] = 0;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x14D] = checksum;
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

void test_vram_banks_and_palette_registers(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0x12);
    bus.write8(0xFF4F, 1);
    check(bus.read8(0xFF4F) == 0xFF, "VBK reads selected bank with unused bits high");
    bus.write8(0x8000, 0x34);
    check(bus.read8(0x8000) == 0x34, "VBK selects VRAM bank 1");
    bus.write8(0xFF4F, 0);
    check(bus.read8(0x8000) == 0x12, "VRAM bank 0 remains independent");

    bus.write8(0xFF68, 0x80);
    bus.write8(0xFF69, 0x1F);
    check(bus.read8(0xFF68) == 0xC1 && bus.read8(0xFF69) == 0xFF,
          "BG palette index auto-increments and palette RAM has index-based reads");
    bus.write8(0xFF69, 0x03);
    bus.write8(0xFF68, 0x80);
    check(bus.read8(0xFF69) == 0x1F,
          "BG palette data is retained in CGB palette RAM");
}

void test_cgb_attributes_and_rgb_rendering(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    // Tile 0 is color index 2 in VRAM bank 1.
    bus.write8(0xFF4F, 1);
    bus.write8(0x8000, 0x00);
    bus.write8(0x8001, 0xFF);
    // Two map entries select tile bank 1 and BG palette 1.
    bus.write8(0x9800, 0);
    bus.write8(0x9801, 0);
    bus.write8(0xFF4F, 0);
    bus.write8(0x9800, 0);
    bus.write8(0x9801, 0);
    bus.write8(0xFF4F, 1);
    bus.write8(0x9800, 0x09);
    bus.write8(0x9801, 0x09);
    bus.write8(0xFF4F, 0);

    // Palette 1, color index 2 = RGB555 blue.
    bus.write8(0xFF68, 0x80U | 12U);
    bus.write8(0xFF69, 0x00);
    bus.write8(0xFF69, 0x7C);
    // OBJ palette 2, color index 2 = red. The sprite uses VRAM bank 1.
    bus.write8(0xFF6A, 0x80U | 20U);
    bus.write8(0xFF6B, 0x1F);
    bus.write8(0xFF6B, 0x00);
    bus.write8(0xFE00, 16);
    bus.write8(0xFE01, 8);
    bus.write8(0xFE02, 0);
    bus.write8(0xFE03, 0x0A);
    bus.write8(0xFF40, 0x93);
    bus.tick(456U * 145U);
    const auto frame = bus.frame_rgba();
    check(frame.size() >= 9U * 4U && frame[0] == 255 && frame[1] == 0 &&
              frame[2] == 0 && frame[3] == 255 &&
              frame[7U * 4U] == 255 && frame[7U * 4U + 1U] == 0 &&
              frame[7U * 4U + 2U] == 0 &&
              frame[8U * 4U] == 0 && frame[8U * 4U + 1U] == 0 &&
              frame[8U * 4U + 2U] == 255,
          "CGB BG/OBJ attributes select banks and RGB555 palettes");
}

void test_dmg_register_isolation(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus dmg(cartridge);
    check(dmg.read8(0xFF4F) == 0xFF && dmg.read8(0xFF68) == 0xFF &&
              dmg.read8(0xFF6C) == 0xFF,
          "CGB-only registers remain unavailable in the DMG model");
    dmg.write8(0xFF4F, 1);
    dmg.write8(0x8000, 0x56);
    check(dmg.read8(0x8000) == 0x56,
          "DMG VRAM mapping is unchanged by CGB register writes");
}

} // namespace

int main() {
    const auto rom_path = make_rom();
    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(rom_path, cartridge, error)) {
        std::cerr << "Could not load test ROM: " << error << '\n';
        return 1;
    }
    steamgb::MemoryBus cgb(cartridge, steamgb::Model::cgb);
    test_vram_banks_and_palette_registers(cgb);
    test_cgb_attributes_and_rgb_rendering(cgb);
    test_dmg_register_isolation(cartridge);
    std::error_code ignored;
    std::filesystem::remove(rom_path, ignored);
    if (failures != 0) {
        std::cerr << failures << " CGB test(s) failed\n";
        return 1;
    }
    std::cout << "CGB VRAM, palette, and rendering tests passed\n";
    return 0;
}
