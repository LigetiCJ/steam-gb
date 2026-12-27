#include "steamgb/memory_bus.hpp"

#include <array>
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

std::filesystem::path make_rom() {
    const auto path = std::filesystem::temp_directory_path() / "steamgb-ppu-test.gb";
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

void test_modes_and_access(steamgb::MemoryBus& bus) {
    check(bus.read8(0xFF40) == 0x91, "bus starts with DMG post-boot LCDC value");
    check(bus.read8(0xFF41) == 0x85 && bus.read8(0xFF44) == 0,
          "bus starts at the documented DMG STAT/LY handoff snapshot");
    check(bus.read8(0xFF47) == 0xFC, "bus starts with DMG post-boot BGP value");
    check(bus.read8(0xFF42) == 0 && bus.read8(0xFF43) == 0 &&
              bus.read8(0xFF45) == 0,
          "bus starts with post-boot scroll and LYC values");
    bus.tick(3);
    check((bus.read8(0xFF41) & 3U) == 1U && bus.read8(0xFF44) == 0,
          "post-boot LY-reset interval remains in mode 1 for its final dots");
    bus.tick(1);
    check((bus.read8(0xFF41) & 3U) == 2U && bus.read8(0xFF44) == 0,
          "post-boot handoff reaches line 0 mode 2 after four dots");
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0x5A);
    bus.write8(0xFE00, 0xA5);
    bus.write8(0xFF40, 0x80);
    check((bus.read8(0xFF41) & 3U) == 2U, "LCD starts in mode 2");
    check(bus.read8(0xFE00) == 0xFF, "OAM is blocked in mode 2");
    bus.write8(0xFE00, 0x11);
    bus.tick(80);
    check((bus.read8(0xFF41) & 3U) == 3U, "mode 3 starts at dot 80");
    check(bus.read8(0x8000) == 0xFF, "VRAM reads are blocked in mode 3");
    bus.write8(0x8000, 0x33);
    bus.tick(172);
    check((bus.read8(0xFF41) & 3U) == 0U, "mode 0 starts at dot 252");
    check(bus.read8(0x8000) == 0x5A, "blocked VRAM writes do not modify VRAM");
    check(bus.read8(0xFE00) == 0xA5, "blocked OAM writes do not modify OAM");
    bus.tick(204);
    check(bus.read8(0xFF44) == 1 && (bus.read8(0xFF41) & 3U) == 2U,
          "visible line is exactly 456 dots");
}

void test_stat_and_vblank(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF41, 0x08); // Mode 0 source only.
    bus.write8(0xFF40, 0x80);
    bus.write8(0xFF0F, 0);
    bus.tick(252);
    check((bus.read8(0xFF0F) & 0x02U) != 0, "mode 0 STAT edge requests LCD STAT");

    bus.write8(0xFF0F, 0);
    bus.tick(1);
    check((bus.read8(0xFF0F) & 0x02U) == 0, "STAT line does not retrigger while high");
    bus.tick(204);
    check((bus.read8(0xFF41) & 3U) == 2U, "line transition leaves mode 0");
    bus.write8(0xFF41, 0);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF40, 0);
    bus.write8(0xFF45, 2);
    bus.write8(0xFF40, 0x80);
    bus.write8(0xFF0F, 0);
    bus.tick(456);
    check(bus.read8(0xFF44) == 1, "LY advances at line boundary");
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF41, 0x40);
    bus.tick(455);
    check((bus.read8(0xFF0F) & 0x02U) == 0, "LYC interrupt waits for a match");
    bus.tick(1);
    check((bus.read8(0xFF44) == 2) && (bus.read8(0xFF0F) & 0x02U) != 0,
          "LYC equality edge requests LCD STAT");

    bus.write8(0xFF41, 0);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF40, 0);
    bus.write8(0xFF40, 0x80);
    bus.write8(0xFF0F, 0);
    bus.tick(143U * 456U);
    check(bus.read8(0xFF44) == 143, "LY advances through visible lines");
    bus.tick(456);
    check(bus.read8(0xFF44) == 144 && (bus.read8(0xFF41) & 3U) == 1U,
          "VBlank begins at LY 144");
    check((bus.read8(0xFF0F) & 0x01U) != 0, "VBlank entry requests VBlank IF");
    check(bus.consume_frame_ready(), "completed frame is announced at VBlank");
    check(!bus.consume_frame_ready(), "frame-ready flag is consumed once");
}

void test_rendering(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0xFF); // Tile 0, row 0: color index 1.
    bus.write8(0x8001, 0x00);
    bus.write8(0xFF47, 0xE4);
    bus.write8(0xFF40, 0x91); // LCD on, BG on, unsigned tile data.
    bus.tick(154U * 456U);
    const auto frame = bus.frame_rgba();
    check(frame.size() == 160U * 144U * 4U, "frame has fixed RGBA8 size");
    check(frame[0] == 170 && frame[1] == 170 && frame[2] == 170 &&
              frame[3] == 255,
          "tile bitplanes and BGP render deterministic RGBA pixels");
    check(frame[4] == 170, "tile bit 7 is the leftmost pixel");
}

void test_window_and_sprite_rendering(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0x00); // BG tile 0 is color 0.
    bus.write8(0x8001, 0x00);
    bus.write8(0x8010, 0x00); // Tile 1 is color 2.
    bus.write8(0x8011, 0xFF);
    bus.write8(0x9C00, 1);
    bus.write8(0xFF47, 0xE4);
    bus.write8(0xFF4A, 0);
    bus.write8(0xFF4B, 7);
    bus.write8(0xFF40, 0xF1); // LCD, window, high map, unsigned tiles, BG.
    bus.tick(154U * 456U);
    check(bus.frame_rgba()[0] == 85, "window origin and window tile map render");

    bus.write8(0xFF40, 0);
    bus.write8(0x8010, 0xFF); // Sprite tile 1 is color 3.
    bus.write8(0x8011, 0xFF);
    bus.write8(0xFE00, 16); // Top of line 0.
    bus.write8(0xFE01, 8);  // Left edge of screen.
    bus.write8(0xFE02, 1);
    bus.write8(0xFE03, 0);
    bus.write8(0xFF48, 0xE4);
    bus.write8(0xFF40, 0x93); // LCD, objects, unsigned tiles, BG.
    bus.tick(154U * 456U);
    check(bus.frame_rgba()[0] == 0 && bus.frame_rgba()[3] == 255,
          "opaque sprite pixel renders with the object palette");
    check(bus.frame_rgba()[32U * 4U] == 255,
          "sprite does not cover the pixel immediately beyond its right edge");
}

void test_apu_bus(steamgb::MemoryBus& bus) {
    bus.write8(0xFF26, 0x80);
    bus.write8(0xFF24, 0x77);
    check(bus.read8(0xFF26) == 0xF0, "APU NR52 reads through MemoryBus");
    check(bus.read8(0xFF24) == 0x77, "APU volume register reads through MemoryBus");
    (void)bus.take_audio_samples();
    bus.tick(1024);
    const auto samples = bus.take_audio_samples();
    check(samples.size() >= 11 && samples.size() <= 12,
          "MemoryBus tick advances APU sample generation");
    check(bus.take_audio_samples().empty(), "audio sample drain removes accumulated PCM");
}

void test_dma(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    for (std::uint16_t i = 0; i < 0xA0; ++i) {
        bus.write8(static_cast<std::uint16_t>(0xC000U + i),
                   static_cast<std::uint8_t>(i ^ 0x5AU));
    }
    bus.write8(0xFF46, 0xC0);
    check(bus.read8(0xC000) == 0xFF, "CPU is restricted during OAM DMA");
    bus.write8(0xFF80, 0x39);
    check(bus.read8(0xFF80) == 0x39, "HRAM remains accessible during OAM DMA");
    bus.tick(640);
    check(bus.read8(0xFE00) == 0x5A && bus.read8(0xFE9F) == 0xC5,
          "OAM DMA copies 160 sequential bytes in 640 T-cycles");
}

} // namespace

int main() {
    steamgb::Cartridge cartridge;
    const auto path = make_rom();
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        std::cerr << "Could not load test cartridge: " << error << '\n';
        std::filesystem::remove(path);
        return 1;
    }
    std::filesystem::remove(path);
    steamgb::MemoryBus bus(cartridge);
    test_modes_and_access(bus);
    test_stat_and_vblank(bus);
    test_rendering(bus);
    test_window_and_sprite_rendering(bus);
    test_apu_bus(bus);
    test_dma(bus);
    return failures == 0 ? 0 : 1;
}
