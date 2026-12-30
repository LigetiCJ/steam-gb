// SPDX-License-Identifier: Apache-2.0

#include "steamgb/memory_bus.hpp"

#include <array>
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
    rom[0x0100] = 0x10; // STOP plus padding for the speed-switch test.
    rom[0x0101] = 0x00;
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
              dmg.read8(0xFF6C) == 0xFF && dmg.read8(0xFF4D) == 0xFF &&
              dmg.read8(0xFF70) == 0xFF && dmg.read8(0xFF55) == 0xFF,
          "CGB-only registers remain unavailable in the DMG model");
    dmg.write8(0xFF4F, 1);
    dmg.write8(0x8000, 0x56);
    check(dmg.read8(0x8000) == 0x56,
          "DMG VRAM mapping is unchanged by CGB register writes");
}

void test_cgb_post_boot_profiles(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus native(cartridge, steamgb::Model::cgb);
    check(native.read8(0xFF00) == 0xFF && native.read8(0xFF02) == 0x7F &&
              native.read8(0xFF46) == 0x00 &&
              native.read8(0xFF04) == 0x26,
          "native CGB starts with its joypad, serial, and DMA handoff values");
    check(native.read8(0xFF4D) == 0x7E && native.read8(0xFF4F) == 0xFE &&
              native.read8(0xFF51) == 0xFF &&
              native.read8(0xFF52) == 0xFF &&
              native.read8(0xFF53) == 0xFF &&
              native.read8(0xFF54) == 0xFF &&
              native.read8(0xFF55) == 0xFF,
          "native CGB extension registers expose their post-boot defaults");
    check(native.read8(0xFF56) == 0x3E && native.read8(0xFF70) == 0xF9 &&
              native.read8(0xFF72) == 0x00 &&
              native.read8(0xFF73) == 0x00 &&
              native.read8(0xFF74) == 0x00 &&
              native.read8(0xFF75) == 0x8F,
          "native CGB IR, WRAM, and undocumented registers start at handoff values");
    check(native.read8(0xFF26) == 0xF0,
          "native CGB APU reset uses the selected post-boot mode");

    steamgb::MemoryBus compatibility(
        cartridge, steamgb::Model::cgb, true);
    check(compatibility.read8(0xFF02) == 0x7E &&
              compatibility.read8(0xFF4D) == 0xFF &&
              compatibility.read8(0xFF4F) == 0xFE &&
              compatibility.read8(0xFF51) == 0xFF &&
              compatibility.read8(0xFF56) == 0xFF &&
              compatibility.read8(0xFF70) == 0xFF,
          "CGB compatibility startup masks native-only IO registers");
    check(compatibility.read8(0xFF26) == 0xF1,
          "CGB compatibility APU reset retains channel 1 activity");
    steamgb::MemoryBus cgb0(
        cartridge, steamgb::Model::cgb, true,
        steamgb::CgbRevision::cgb0);
    check(cgb0.read8(0xFF04) == 0x28,
          "CGB0 starts with its revision-specific DIV handoff phase");
    check(compatibility.read8(0xFF68) == 0xC8 &&
              compatibility.read8(0xFF6A) == 0xD0 &&
              compatibility.read8(0xFF69) == 0xFF &&
              compatibility.read8(0xFF6B) == 0xFF,
          "CGB compatibility palette ports retain their boot-ROM index state");
    compatibility.write8(0xFF4C, 0x04);
    check(compatibility.read8(0xFF4C) == 0xFF,
          "post-boot KEY0 remains locked against cartridge writes");

    steamgb::Cpu cpu;
    cpu.reset_cgb_compatibility();
    const auto& registers = cpu.registers();
    check(registers.a == 0x11 && registers.f == 0x80 &&
              registers.bc() == 0x0000 && registers.de() == 0x0008 &&
              registers.hl() == 0x007C && registers.pc == 0x0100,
          "CGB compatibility CPU starts at the documented post-boot state");
    cpu.reset_cgb_compatibility(0x43);
    check(cpu.registers().b == 0x43 && cpu.registers().hl() == 0x991A,
          "CGB compatibility boot register seed selects the checksum-dependent HL");

    compatibility.write8(0xFF40, 0);
    compatibility.write8(0xFF4F, 1);
    check(compatibility.read8(0xFF4F) == 0xFE,
          "VBK remains in bank zero for a monochrome cartridge");
    compatibility.write8(0x8000, 0xFF); // Color index 1.
    compatibility.write8(0x8001, 0);
    compatibility.write8(0xFF47, 0x08); // Remap index 1 to boot palette color 2.
    compatibility.write8(0xFF40, 0x91);
    compatibility.tick(456U * 145U);
    const auto frame = compatibility.frame_rgba();
    check(frame[0] == 0 && frame[1] == 99 && frame[2] == 198,
          "CGB compatibility uses DMG BGP to select a boot palette color");
}

void test_wram_banking(steamgb::MemoryBus& bus) {
    bus.write8(0xC123, 0x11);
    bus.write8(0xD123, 0x21);
    bus.write8(0xFF70, 2);
    bus.write8(0xD123, 0x22);
    check(bus.read8(0xC123) == 0x11,
          "CGB WRAM bank zero remains fixed in the C000 window");
    check(bus.read8(0xD123) == 0x22 &&
              bus.read8(0xF123) == 0x22,
          "SVBK selects the D000 bank and its echo");
    bus.write8(0xFF70, 0);
    check(bus.read8(0xFF70) == 0xF8 && bus.read8(0xD123) == 0x21,
          "SVBK zero reads back as zero while selecting bank one");
}

void test_speed_switch(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge, steamgb::Model::cgb);
    steamgb::Cpu cpu;
    cpu.reset_cgb();
    bus.write8(0xFF4D, 1);
    check(bus.read8(0xFF4D) == 0x7F,
          "KEY1 exposes the prepare bit with unused bits high");
    check(cpu.step(bus) == 8 && !cpu.stopped(),
          "CGB STOP consumes KEY1 prepare as a speed switch");
    check(bus.read8(0xFF4D) == 0xFE,
          "KEY1 reports double speed and clears the prepare bit");
    const auto div_before = bus.read8(0xFF04);
    bus.tick(512);
    check(bus.read8(0xFF04) == static_cast<std::uint8_t>(div_before + 2U),
          "double speed advances DIV twice as fast as base-clock peripherals");

    steamgb::MemoryBus normal_clock(cartridge, steamgb::Model::cgb);
    steamgb::MemoryBus double_clock(cartridge, steamgb::Model::cgb);
    double_clock.write8(0xFF4D, 1);
    check(double_clock.handle_stop(),
          "bus consumes CGB STOP when KEY1 is prepared");
    normal_clock.tick(256);
    double_clock.tick(512);
    check(normal_clock.read8(0xFF44) == double_clock.read8(0xFF44) &&
              (normal_clock.read8(0xFF41) & 0x03U) ==
                  (double_clock.read8(0xFF41) & 0x03U),
          "PPU remains on the base clock across a speed switch");

    double_clock.write8(0xFF40, 0);
    double_clock.write8(0xC09F, 0x62);
    double_clock.write8(0xFF46, 0xC0);
    double_clock.tick(8 + 639);
    check(double_clock.read8(0xFE9F) == 0xFF, "DMA owns OAM until the last CPU M-cycle");
    double_clock.tick(1);
    check(double_clock.read8(0xFE9F) == 0x62,
          "double-speed OAM DMA copies all 160 bytes in 640 CPU T-cycles");

    steamgb::MemoryBus ordinary_stop(cartridge, steamgb::Model::cgb);
    steamgb::Cpu stopped_cpu;
    stopped_cpu.reset_cgb();
    (void)stopped_cpu.step(ordinary_stop);
    check(stopped_cpu.stopped(),
          "CGB STOP without KEY1 prepare enters the stopped state");
}

void test_hdma(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    for (std::uint16_t i = 0; i < 16; ++i) {
        bus.write8(static_cast<std::uint16_t>(0xC000U + i),
                   static_cast<std::uint8_t>(0x80U + i));
    }
    bus.write8(0xFF51, 0xC0);
    bus.write8(0xFF52, 0x00);
    bus.write8(0xFF53, 0x00);
    bus.write8(0xFF54, 0x00);
    bus.write8(0xFF55, 0x00); // One general-DMA block.
    bus.tick(4);
    check(bus.take_stall_cycles() == 28,
          "general DMA stalls the CPU for the remainder of the 32-dot block");
    for (std::uint16_t i = 0; i < 16; ++i) {
        check(bus.read8(static_cast<std::uint16_t>(0x8000U + i)) ==
                  static_cast<std::uint8_t>(0x80U + i),
              "general DMA copies each byte into VRAM");
    }
    check(bus.read8(0xFF55) == 0xFF,
          "completed general DMA reports no remaining blocks");

    bus.write8(0xFF40, 0x80);
    bus.tick(100);
    check((bus.read8(0xFF41) & 0x03U) == 3U,
          "test setup reaches transfer mode before requesting HBlank DMA");
    bus.write8(0xFF51, 0xC0);
    bus.write8(0xFF52, 0x00);
    bus.write8(0xFF53, 0x00);
    bus.write8(0xFF54, 0x20);
    bus.write8(0xFF55, 0x80); // One HBlank-DMA block.
    bus.tick(4);
    check(bus.read8(0xFF55) == 0x00,
          "HBlank DMA waits for mode 0 before transferring");
    bus.tick(300);
    check(bus.read8(0xFF55) == 0xFF &&
              bus.read8(0x8020) == 0x80 &&
              bus.read8(0x802F) == 0x8F,
          "HBlank DMA transfers a complete block during mode 0");

    bus.write8(0xFF40, 0);
    bus.write8(0xFF40, 0x80);
    bus.tick(100);
    bus.write8(0xFF51, 0xC0);
    bus.write8(0xFF52, 0x00);
    bus.write8(0xFF53, 0x00);
    bus.write8(0xFF54, 0x40);
    bus.write8(0xFF55, 0x80);
    bus.set_cpu_halted(true);
    bus.tick(456);
    check(bus.read8(0xFF55) == 0x00,
          "HBlank DMA stays pending while the CPU is halted");
    bus.set_cpu_halted(false);
    bus.tick(456);
    bus.write8(0xFF40, 0);
    check(bus.read8(0xFF55) == 0xFF &&
              bus.read8(0x8040) == 0x80,
          "pending HBlank DMA resumes on a later HBlank after HALT");
}

void test_pcm_and_infrared(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge, steamgb::Model::cgb);
    bus.write8(0xFF26, 0);
    check(bus.read8(0xFF76) == 0 && bus.read8(0xFF77) == 0, "Powered-off PCM taps are zero");
    bus.write8(0xFF26, 0x80);
    bus.write8(0xFF11, 0x80);
    bus.write8(0xFF12, 0x50);
    bus.write8(0xFF14, 0x80);
    bus.write8(0xFF16, 0x80);
    bus.write8(0xFF17, 0xA0);
    bus.write8(0xFF19, 0x80);
    bus.write8(0xFF25, 0); // No speaker routing.
    bus.write8(0xFF76, 0xFF);
    check(bus.read8(0xFF76) == 0xA5, "PCM12 exposes the raw duty/envelope outputs and ignores writes");

    bus.write8(0xFF30, 0xBC);
    bus.write8(0xFF1A, 0x80);
    bus.write8(0xFF1C, 0x20);
    bus.write8(0xFF1D, 0xFF);
    bus.write8(0xFF1E, 0x87);
    bus.tick(2);
    check(bus.read8(0xFF77) == 0x0C, "PCM34 exposes the current wave sample before mixing");

    bus.set_infrared_input(true);
    check(bus.read8(0xFF56) == 0x3E, "RP ignores received light while its receiver is disabled");
    bus.write8(0xFF56, 0xC0);
    check(bus.read8(0xFF56) == 0xFC && !bus.infrared_emitting(), "RP detects light with active-low bit 1");
    bus.set_infrared_input(false);
    check(bus.read8(0xFF56) == 0xFE, "RP reports no light once input is cleared");
    bus.write8(0xFF56, 1);
    check(bus.infrared_emitting(), "RP exposes the LED output");
}

void test_cgb_fetch_row_latch(steamgb::Cartridge& cartridge) {
    using Rgb = std::array<std::uint8_t, 3>;
    const auto first_pixel = [&](steamgb::CgbRevision revision) {
        steamgb::MemoryBus bus(cartridge, steamgb::Model::cgb, false, revision);
        bus.write8(0xFF40, 0);
        bus.write8(0x8000, 0xFF); // Row 0 low bitplane = 1; high bitplane = 0.
        bus.write8(0x8003, 0xFF); // Row 1 high bitplane = 1.
        bus.write8(0xFF68, 0x82);
        bus.write8(0xFF69, 0x1F); // Color 1 = red.
        bus.write8(0xFF69, 0);
        bus.write8(0xFF68, 0x86);
        bus.write8(0xFF69, 0xE0); // Color 3 = green.
        bus.write8(0xFF69, 3);
        bus.write8(0xFF40, 0x91);
        // CGB-C has read the low plane; CGB-D has already latched SCY
        // at its map read, even though it has not read either plane yet.
        bus.tick(85);
        bus.write8(0xFF42, 1);
        check(bus.read8(0xFF42) == 1, "SCY CPU readback is immediate");
        bus.tick(456U * 144U);
        const auto rgba = bus.frame_rgba();
        return Rgb{rgba[0], rgba[1], rgba[2]};
    };
    check(first_pixel(steamgb::CgbRevision::cgb_abcde) == Rgb{0, 255, 0},
          "Early CGB revisions can read the two tile planes from different rows");
    check(first_pixel(steamgb::CgbRevision::cgb_d) == Rgb{255, 0, 0},
          "CGB-D takes both tile planes from the latched row");
}

void test_cgb_window_right_edge(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge, steamgb::Model::cgb);
    bus.write8(0xFF40, 0);
    bus.write8(0xFF68, 0x80);
    bus.write8(0xFF69, 0xFF);
    bus.write8(0xFF69, 0x7F); // BG color 0 is white.
    bus.write8(0xFF69, 0x1F);
    bus.write8(0xFF69, 0x00); // Window color 1 is red.
    bus.write8(0x8010, 0xFF);
    bus.write8(0x8012, 0xFF);
    bus.write8(0x9C00, 1);
    bus.write8(0xFF4A, 0);
    bus.write8(0xFF4B, 166);
    bus.write8(0xFF40, 0xF1);
    bus.tick(456);
    bus.write8(0xFF40, 0xD1);
    bus.write8(0xFF40, 0xF1);
    bus.tick(456U * 144U);
    const auto rgba = bus.frame_rgba();
    const auto green = [&](std::size_t x, std::size_t y) { return rgba[(y * 160 + x) * 4 + 1]; };
    check(green(158, 0) == 255 && green(159, 0) == 0, "CGB displays one window pixel at WX=166");
    check(green(159, 1) == 255, "Disabling the native window clears the latched WY match");
}

void test_cgb_c_oam_irq_leads_stat(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge, steamgb::Model::cgb);
    bus.write8(0xFF40, 0);
    bus.write8(0xFF41, 0x20);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF40, 0x91);
    bus.tick(449); // LCD enable starts at dot 2, so this is dot 451.
    check((bus.read8(0xFF0F) & 2U) == 0, "CGB-C has no OAM interrupt before the early edge");
    bus.tick(1);
    check((bus.read8(0xFF0F) & 2U) != 0 &&
              (bus.read8(0xFF41) & 3U) == 0 && bus.read8(0xFF44) == 0,
          "CGB-C requests STAT for the next OAM scan while LY and STAT still report HBlank");
    bus.write8(0xFF0F, 0);
    bus.tick(4);
    check((bus.read8(0xFF41) & 3U) == 2 && bus.read8(0xFF44) == 1 &&
              (bus.read8(0xFF0F) & 2U) == 0,
          "CGB-C does not request a second STAT interrupt when the OAM mode becomes visible");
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
    test_wram_banking(cgb);
    test_hdma(cgb);
    test_cgb_attributes_and_rgb_rendering(cgb);
    test_dmg_register_isolation(cartridge);
    test_cgb_post_boot_profiles(cartridge);
    test_speed_switch(cartridge);
    test_pcm_and_infrared(cartridge);
    test_cgb_fetch_row_latch(cartridge);
    test_cgb_window_right_edge(cartridge);
    test_cgb_c_oam_irq_leads_stat(cartridge);
    std::error_code ignored;
    std::filesystem::remove(rom_path, ignored);
    if (failures != 0) {
        std::cerr << failures << " CGB test(s) failed\n";
        return 1;
    }
    std::cout << "CGB VRAM, palette, and rendering tests passed\n";
    return 0;
}
