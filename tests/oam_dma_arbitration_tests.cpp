// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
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

void test_dmg_post_boot_register_snapshot(steamgb::MemoryBus& bus) {
    check(bus.read8(0xFF00) == 0xCF,
          "both JOYP groups are selected at the DMG handoff");
    check(bus.read8(0xFF01) == 0x00, "SB starts at the DMG handoff value");
    check(bus.read8(0xFF02) == 0x7E, "SC starts at the DMG handoff value");
    check(bus.read8(0xFF04) == 0xAB, "DIV reads AB at the DMG handoff");
    check(bus.read8(0xFF0F) == 0xE1, "IF starts at the DMG handoff value");
    check(bus.read8(0xFFFF) == 0x00, "IE unused high bits read as zero");
}

std::filesystem::path make_rom() {
    const auto path =
        std::filesystem::temp_directory_path() / "steamgb-oam-dma-arbitration-test.gb";
    constexpr std::size_t bank_size = 0x4000U;
    std::vector<std::uint8_t> rom(8U * bank_size);
    for (std::size_t address = 0; address < rom.size(); ++address) {
        rom[address] = static_cast<std::uint8_t>(
            ((address >> 8U) ^ address ^ (address >> 14U)) & 0xFFU
        );
    }
    rom[0x0000] = 0x35;
    rom[0x147] = 0x1B; // MBC5 with RAM, as used by sources-GS.
    rom[0x148] = 0x02; // Eight 16 KiB ROM banks.
    rom[0x149] = 0x02; // 8 KiB cartridge RAM.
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

void test_dma_from_video_bus(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0x00);
    bus.write8(0xC000, 0xA5);
    bus.write8(0xFF80, 0x5A);
    bus.write8(0xFF46, 0x80); // VRAM source: video bus is occupied.

    check(bus.read8(0xFE00) == 0x00,
          "OAM remains accessible immediately after a fresh DMA start");
    bus.tick(4);
    check(bus.read8(0xFE00) == 0x00,
          "OAM remains accessible during DMA's first M-cycle delay");
    bus.tick(4);

    check(bus.read8(0xC000) == 0xA5,
          "DMA from VRAM leaves external WRAM CPU-accessible");
    check(bus.read8(0x0000) == 0x35,
          "DMA from VRAM leaves external cartridge ROM CPU-accessible");
    check(bus.read8(0x8000) == 0xFF,
          "DMA blocks CPU access to VRAM");
    check(bus.read8(0xFE00) == 0xFF,
          "DMA blocks CPU access to OAM");
    check(bus.read8(0xFF80) == 0x5A,
          "DMA leaves HRAM CPU-accessible");
    check(bus.read8(0xFFFF) == 0x00,
          "IE remains internally accessible and reads its normal reset value");

    bus.write8(0xC000, 0x3C);
    check(bus.read8(0xC000) == 0x3C,
          "CPU writes to the free external bus succeed during VRAM DMA");
    bus.write8(0x8000, 0x77);
    check(bus.read8(0x8000) == 0xFF,
          "CPU writes to the occupied video bus are ignored during DMA");
    bus.tick(640);
    check(bus.read8(0x8000) == 0x00,
          "a blocked CPU write does not alter VRAM after DMA ends");
}

void test_dma_from_external_bus(steamgb::MemoryBus& bus) {
    bus.tick(640);
    bus.write8(0xC000, 0xA5);
    bus.write8(0xFF0F, 0x00);
    bus.write8(0xFF46, 0xC0); // WRAM source: external bus is occupied.
    bus.tick(8);

    check(bus.read8(0xC000) == 0xFF,
          "DMA blocks CPU reads from its external source bus");
    check(bus.read8(0x0000) == 0xFF,
          "DMA blocks CPU reads from cartridge ROM sharing the source bus");
    check(bus.read8(0x8000) == 0xFF,
          "DMA still blocks the video bus when its source is external");
    check(bus.read8(0xFF0F) == 0xE0,
          "internal I/O remains accessible during external-bus DMA");
    check(bus.read8(0xFFFF) == 0x00,
          "IE remains internally accessible during external-bus DMA");
    check(bus.read8(0xFF80) == 0x5A,
          "HRAM remains accessible during external-bus DMA");

    bus.write8(0xC000, 0x3C);
    bus.write8(0xFF0F, 0x04);
    bus.write8(0xFFFF, 0x15);
    check(bus.read8(0xC000) == 0xFF,
          "CPU writes to the occupied external bus are ignored");
    check(bus.read8(0xFF0F) == 0xE4,
          "CPU writes to internal I/O succeed during external-bus DMA");
    check(bus.read8(0xFFFF) == 0x15,
          "CPU writes to IE succeed during external-bus DMA");
    bus.tick(640);
    check(bus.read8(0xC000) == 0xA5,
          "a blocked CPU write does not alter WRAM after DMA ends");
}

void test_dma_restart_keeps_old_source_during_startup(steamgb::MemoryBus& bus) {
    bus.write8(0xFF46, 0x80);
    bus.tick(8);
    check(bus.read8(0xC000) == 0xA5,
          "video-source DMA leaves the external bus free before restart");

    bus.write8(0xFF46, 0xC0);
    check(bus.read8(0xC000) == 0xA5,
          "restarting DMA does not immediately release the old source bus");
    bus.tick(4);
    check(bus.read8(0xC000) == 0xA5,
          "the old DMA remains in effect during the restart delay");
    bus.tick(4);
    check(bus.read8(0xC000) == 0xFF,
          "the new external source bus is occupied once restarted DMA begins");
    bus.tick(640);
}

void test_dma_source_pages(steamgb::MemoryBus& bus) {
    constexpr std::array<std::uint8_t, 13> source_pages{
        0x00, 0x3F, 0x40, 0x7F, 0x80, 0x9F, 0xA0,
        0xBF, 0xC0, 0xDF, 0xE0, 0xFE, 0xFF,
    };
    constexpr std::size_t kDmaLength = 0xA0;

    bus.write8(0xFF40, 0x00);
    bus.write8(0x0000, 0x0A); // Enable MBC5 cartridge RAM.
    for (std::uint16_t offset = 0; offset < 0x2000U; ++offset) {
        bus.write8(
            static_cast<std::uint16_t>(0x8000U + offset),
            static_cast<std::uint8_t>((offset * 3U + 0x51U) & 0xFFU)
        );
        bus.write8(
            static_cast<std::uint16_t>(0xA000U + offset),
            static_cast<std::uint8_t>((offset * 5U + 0x27U) & 0xFFU)
        );
    }
    for (std::uint16_t offset = 0; offset < 0x2000U; ++offset) {
        bus.write8(
            static_cast<std::uint16_t>(0xC000U + offset),
            static_cast<std::uint8_t>((offset * 7U + 0x93U) & 0xFFU)
        );
    }

    for (const auto page : source_pages) {
        const auto source = static_cast<std::uint16_t>(page) << 8U;
        const auto expected_source =
            (page == 0xFEU || page == 0xFFU)
                ? static_cast<std::uint16_t>(source - 0x2000U)
                : source;
        std::array<std::uint8_t, kDmaLength> expected{};
        for (std::size_t index = 0; index < expected.size(); ++index) {
            expected[index] = bus.read8(static_cast<std::uint16_t>(
                expected_source + index
            ));
        }

        bus.write8(0xFF46, page);
        bus.tick(648); // One startup M-cycle plus all 160 byte transfers.

        bool matches = true;
        for (std::size_t index = 0; index < expected.size(); ++index) {
            if (bus.read8(static_cast<std::uint16_t>(0xFE00U + index)) !=
                expected[index]) {
                matches = false;
                break;
            }
        }
        const auto message =
            "DMA copies the verified source page $" +
            (page < 0x10U ? std::string("0") : std::string()) +
            [] (std::uint8_t value) {
                constexpr char digits[] = "0123456789ABCDEF";
                std::string result;
                result += digits[value >> 4U];
                result += digits[value & 0x0FU];
                return result;
            }(page) +
            " into OAM";
        check(matches, message.c_str());
    }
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
    test_dma_from_video_bus(bus);
    test_dma_from_external_bus(bus);
    test_dma_restart_keeps_old_source_during_startup(bus);
    test_dma_source_pages(bus);
    return failures == 0 ? 0 : 1;
}
