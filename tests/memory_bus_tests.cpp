// SPDX-License-Identifier: Apache-2.0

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
    auto path = std::filesystem::temp_directory_path() / "steamgb-memory-bus-test.gb";
    std::vector<std::uint8_t> rom(0x8000U, 0);
    rom[0x0000] = 0x35;
    rom[0x4000] = 0x71;
    rom[0x147] = 0x00;
    rom[0x148] = 0x00;
    rom[0x149] = 0x00;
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

void test_address_mapping(steamgb::MemoryBus& bus) {
    bus.write8(0x8000, 0x12);
    bus.write8(0x9FFF, 0x23);
    check(bus.read8(0x8000) == 0x12 && bus.read8(0x9FFF) == 0x23, "VRAM mapping");

    bus.write8(0xC000, 0x34);
    bus.write8(0xD000, 0x56);
    bus.write8(0xDFFF, 0x45);
    check(bus.read8(0xC000) == 0x34 && bus.read8(0xD000) == 0x56 &&
              bus.read8(0xDFFF) == 0x45,
          "WRAM's two 4 KiB banks map independently");

    bus.write8(0xFE00, 0x56);
    bus.write8(0xFE9F, 0x67);
    check(bus.read8(0xFE00) == 0x56 && bus.read8(0xFE9F) == 0x67, "OAM mapping");
    bus.write8(0xFEA0, 0x99);
    check(bus.read8(0xFEA0) == 0xFF, "unusable memory reads as 0xFF");

    bus.write8(0xFF80, 0x78);
    bus.write8(0xFFFE, 0x89);
    check(bus.read8(0xFF80) == 0x78 && bus.read8(0xFFFE) == 0x89, "HRAM mapping");
}

void test_dmg_post_boot_register_snapshot(steamgb::MemoryBus& bus) {
    check(bus.read8(0xFF00) == 0xCF, "DMG post-boot JOYP value");
    check(bus.read8(0xFF01) == 0x00, "DMG post-boot SB value");
    check(bus.read8(0xFF02) == 0x7E, "DMG post-boot SC value");
    check(bus.read8(0xFF04) == 0xAB, "DMG post-boot DIV value");
    check(bus.read8(0xFF05) == 0x00 && bus.read8(0xFF06) == 0x00,
          "DMG post-boot TIMA/TMA values");
    check(bus.read8(0xFF07) == 0xF8, "DMG post-boot TAC value");
    check(bus.read8(0xFF0F) == 0xE1, "DMG post-boot IF value");
    check(bus.read8(0xFF10) == 0x80 && bus.read8(0xFF12) == 0xF3,
          "DMG post-boot APU channel 1 values");
    check(bus.read8(0xFF24) == 0x77 && bus.read8(0xFF25) == 0xF3 &&
              bus.read8(0xFF26) == 0xF1,
          "DMG post-boot APU mixer/master values");
}

void test_echo_ram(steamgb::MemoryBus& bus) {
    bus.write8(0xC123, 0xA5);
    check(bus.read8(0xE123) == 0xA5, "echo reads mirror WRAM");
    bus.write8(0xFDFF, 0x5A);
    check(bus.read8(0xDDFF) == 0x5A, "echo writes mirror WRAM");
    bus.write8(0xD123, 0xC3);
    check(bus.read8(0xF123) == 0xC3,
          "echo address F000 mirrors the switchable WRAM bank");
}

void test_interrupts(steamgb::MemoryBus& bus) {
    bus.write8(0xFF0F, 0);
    bus.request_interrupt(steamgb::MemoryBus::Interrupt::timer);
    check(bus.read8(0xFF0F) == 0xE4, "interrupt request sets IF and reads unused bits high");
    bus.write8(0xFFFF, 0x15);
    check(bus.read8(0xFFFF) == 0x15, "IE reads back low interrupt enables");
    bus.write8(0xFFFF, 0xE0);
    check(bus.read8(0xFFFF) == 0xE0,
          "IE retains the values written to its unused high bits");
}

void test_unused_io_reads_high(steamgb::MemoryBus& bus) {
    constexpr std::array<std::uint16_t, 9> addresses{
        0xFF03, 0xFF08, 0xFF0E, 0xFF4C, 0xFF50,
        0xFF60, 0xFF6F, 0xFF70, 0xFF7F
    };
    for (const auto address : addresses) {
        bus.write8(address, 0x00);
        check(bus.read8(address) == 0xFF,
              "unused DMG I/O reads ones regardless of writes");
        bus.write8(address, 0xFF);
        check(bus.read8(address) == 0xFF,
              "unused DMG I/O remains unimplemented after all-ones write");
    }
}

void test_joypad(steamgb::MemoryBus& bus) {
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF00, 0x20); // Select the direction group.
    bus.set_joypad_button(steamgb::MemoryBus::JoypadButton::right, true);
    check((bus.read8(0xFF00) & 0x0FU) == 0x0E, "selected direction button is active low");
    check((bus.read8(0xFF0F) & 0x10U) != 0, "button press requests joypad interrupt");

    bus.write8(0xFF0F, 0);
    bus.write8(0xFF00, 0x10); // Select the action group.
    bus.set_joypad_button(steamgb::MemoryBus::JoypadButton::a, true);
    check((bus.read8(0xFF00) & 0x0FU) == 0x0E, "selected action button is active low");
    bus.write8(0xFF00, 0x30);
    check((bus.read8(0xFF00) & 0x0FU) == 0x0F, "unselected buttons do not affect JOYP lines");
}

void test_timer_and_divider(steamgb::MemoryBus& bus) {
    bus.write8(0xFF04, 0);
    bus.tick(255);
    check(bus.read8(0xFF04) == 0, "DIV upper byte remains zero before 256 cycles");
    bus.tick(1);
    check(bus.read8(0xFF04) == 1, "DIV advances once per 256 T-cycles");

    bus.write8(0xFF0F, 0);
    bus.write8(0xFF04, 0);
    bus.write8(0xFF05, 0);
    bus.write8(0xFF07, 0x05); // Enable, divider bit 3: one increment per 16 cycles.
    bus.tick(15);
    check(bus.read8(0xFF05) == 0, "TIMA waits for selected divider falling edge");
    bus.tick(1);
    check(bus.read8(0xFF05) == 1, "TIMA increments at selected divider frequency");

    bus.write8(0xFF04, 0);
    bus.write8(0xFF05, 0xFF);
    bus.write8(0xFF06, 0x42);
    bus.write8(0xFF0F, 0);
    bus.tick(16);
    check(bus.read8(0xFF05) == 0, "TIMA overflow enters pending reload");
    bus.tick(4);
    check(bus.read8(0xFF05) == 0x42, "TIMA reloads from TMA");
    check((bus.read8(0xFF0F) & 0x04U) != 0, "timer reload requests timer interrupt");
}

void test_ppu_cpu_access_phases(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus read_bus(cartridge);
    check((read_bus.read8(0xFF41) & 0x03U) == 1,
          "post-boot handoff initially reports PPU mode 1");
    check((read_bus.read8_cycle(0xFF41) & 0x03U) == 1,
          "STAT read preserves PRE mode on its transition M-cycle");
    check((read_bus.read8(0xFF41) & 0x03U) == 2,
          "PPU has advanced to mode 2 after the four-T read cycle");

    steamgb::MemoryBus write_bus(cartridge);
    write_bus.tick(4);  // Finish the post-boot handoff at line 0, dot 0.
    write_bus.tick(82); // Leave three T-cycles before the startup SCX sample.
    write_bus.write8_cycle(0xFF43, 3); // The T4F write reaches the PPU after dot 85.
    write_bus.tick(166);
    check((write_bus.read8(0xFF41) & 0x03U) == 0,
          "video-register write is committed at its T4F phase");
}

void test_video_bus_reads_sample_at_t3r(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus vram_bus(cartridge);
    vram_bus.write8(0x8000, 0x24);
    vram_bus.tick(4);  // Mode 2, dot 0.
    vram_bus.tick(77); // Three dots before the Mode 2->3 transition.
    check(vram_bus.read8(0x8000) == 0x24,
          "VRAM remains readable in mode 2 before the transition M-cycle");
    check(vram_bus.read8_cycle(0x8000) == 0xFF,
          "VRAM read sees the PPU edge before a coincident T3R sample");

    steamgb::MemoryBus oam_bus(cartridge);
    oam_bus.write8(0xFE00, 0x42);
    oam_bus.tick(4);  // Mode 2, dot 0.
    oam_bus.tick(77); // Three dots before the Mode 2->3 transition.
    check(oam_bus.read8_cycle(0xFE00) == 0xFF,
          "OAM read sees the PPU edge before a coincident T3R sample");
}

void test_cpu_oam_write_uses_strobe_context(steamgb::Cartridge& cartridge) {
    const auto attempt = [&cartridge](std::uint16_t start_dot) {
        steamgb::MemoryBus bus(cartridge);
        bus.write8(0xFE00, 0x11); // Initialize while OAM is accessible.
        bus.tick(4);              // Finish handoff at mode 2, dot 0.
        bus.tick(start_dot);
        bus.write8_cycle(0xFE00, 0xA5);
        bus.write8(0xFF40, 0);    // Make OAM readable after the attempted write.
        return bus.read8(0xFE00);
    };

    check(attempt(72) == 0x11,
          "MemoryBus rejects an OAM strobe before the mode-edge permit");
    check(attempt(76) == 0xA5,
          "MemoryBus passes the T4F OAM strobe context to the PPU permit");
    check(attempt(80) == 0x11,
          "MemoryBus rejects an OAM strobe after the mode-edge permit");
}

void test_cpu_oam_write_keeps_dma_arbitration(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    bus.write8(0xC000, 0x42);
    bus.write8(0xFF46, 0xC0);
    bus.tick(8); // Finish DMA startup; OAM now belongs to DMA.
    bus.write8_cycle(0xFE00, 0xA5);
    bus.tick(640);
    bus.write8(0xFF40, 0); // Disable LCD so the completed OAM byte is readable.
    check(bus.read8(0xFE00) == 0x42,
          "T4F-context OAM write remains blocked while DMA owns OAM");
}

void test_cartridge_passthrough(steamgb::MemoryBus& bus, steamgb::Cartridge& cartridge) {
    check(bus.read8(0x0000) == cartridge.read(0x0000), "fixed cartridge ROM passes through bus");
    check(bus.read8(0x4000) == cartridge.read(0x4000), "switchable cartridge ROM passes through bus");
    bus.write8(0x0000, 0x0A); // No effect for ROM-only cartridge.
    check(bus.read8(0x0000) == 0x35, "ROM writes are delegated to cartridge mapper");
}

} // namespace

int main() {
    const auto path = make_rom();
    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        std::cerr << "Could not load test cartridge: " << error << '\n';
        std::filesystem::remove(path);
        return 1;
    }
    std::filesystem::remove(path);

    steamgb::MemoryBus bus(cartridge);
    test_dmg_post_boot_register_snapshot(bus);
    test_address_mapping(bus);
    test_echo_ram(bus);
    test_interrupts(bus);
    test_unused_io_reads_high(bus);
    test_joypad(bus);
    test_timer_and_divider(bus);
    test_ppu_cpu_access_phases(cartridge);
    test_video_bus_reads_sample_at_t3r(cartridge);
    test_cpu_oam_write_uses_strobe_context(cartridge);
    test_cpu_oam_write_keeps_dma_arbitration(cartridge);
    test_cartridge_passthrough(bus, cartridge);
    return failures == 0 ? 0 : 1;
}
