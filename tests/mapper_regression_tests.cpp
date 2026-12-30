// SPDX-License-Identifier: Apache-2.0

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

void add_valid_header_logo(std::vector<std::uint8_t>& rom, std::size_t bank_offset);

std::filesystem::path make_rom(
    const std::string& name,
    std::uint8_t type,
    std::uint8_t rom_size_code,
    std::uint8_t ram_size_code,
    bool menu_at_end = false
) {
    const std::size_t bank_count = std::size_t{2} << rom_size_code;
    std::vector<std::uint8_t> rom(bank_count * 0x4000U, 0);
    for (std::size_t bank = 0; bank < bank_count; ++bank) {
        const auto offset = bank * 0x4000U;
        rom[offset] = static_cast<std::uint8_t>(bank & 0xFFU);
        rom[offset + 1U] = static_cast<std::uint8_t>((bank >> 8U) & 0x01U);
    }
    const auto header_base = menu_at_end ? rom.size() - 0x8000U : 0;
    rom[header_base + 0x147] = type;
    rom[header_base + 0x148] = rom_size_code;
    rom[header_base + 0x149] = ram_size_code;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[header_base + address] - 1U);
    }
    rom[header_base + 0x14D] = checksum;
    if (menu_at_end) add_valid_header_logo(rom, header_base);

    const auto path = std::filesystem::temp_directory_path() /
        ("steamgb-" + name + "-mapper-test.gb");
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

void add_valid_header_logo(std::vector<std::uint8_t>& rom, std::size_t bank_offset) {
    constexpr std::uint8_t logo[]{
        0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B,
        0x03, 0x73, 0x00, 0x83, 0x00, 0x0C, 0x00, 0x0D,
        0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
        0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99,
        0xBB, 0xBB, 0x67, 0x63, 0x6E, 0x0E, 0xEC, 0xCC,
        0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E,
    };
    for (std::size_t i = 0; i < sizeof(logo); ++i) {
        rom[bank_offset + 0x0104U + i] = logo[i];
    }
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x0134U; address <= 0x014CU; ++address) {
        checksum = static_cast<std::uint8_t>(
            checksum - rom[bank_offset + address] - 1U
        );
    }
    rom[bank_offset + 0x014DU] = checksum;
}

bool load_cartridge(
    const std::filesystem::path& path,
    steamgb::Cartridge& cartridge,
    steamgb::MapperOverride mapper = steamgb::MapperOverride::automatic
) {
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error, mapper)) {
        std::cerr << "FAIL: unable to load generated ROM: " << error << '\n';
        ++failures;
        return false;
    }
    return true;
}

void test_mbc30() {
    const auto path = make_rom("mbc30", 0x10, 7, 5);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        check(cart.header().mapper == steamgb::MapperType::mbc30,
              "Expanded MBC3 capacity selects MBC30");
        cart.write(0x2000, 0x80);
        check(cart.read(0x4000) == 0x80, "MBC30 keeps ROM bank bit 7");
        cart.write(0x0000, 0x0A);
        cart.write(0x4000, 7);
        cart.write(0xA000, 0x7E);
        cart.write(0x4000, 3);
        check(cart.read(0xA000) == 0xFF, "MBC30 exposes independent upper SRAM banks");
        cart.write(0x4000, 7);
        check(cart.read(0xA000) == 0x7E, "MBC30 bank 7 can be read back");
        cart.write(0x4000, 8);
        cart.write(0xA000, 42);
        const auto saved = cart.battery_data();
        steamgb::Cartridge restored;
        if (load_cartridge(path, restored)) {
            check(restored.restore_battery_data(saved), "MBC30 SRAM and RTC restore");
            restored.write(0, 0x0A);
            restored.write(0x4000, 7);
            check(restored.read(0xA000) == 0x7E, "MBC30 upper SRAM bank persists");
            restored.write(0x4000, 8);
            check(restored.read(0xA000) == 42, "MBC30 RTC persists after SRAM banks");
        }
    }
    std::filesystem::remove(path);
}

void test_mmm01() {
    const auto physical = make_rom("mmm01-physical", 0x0B, 4, 0, true);
    steamgb::Cartridge physical_cart;
    if (load_cartridge(physical, physical_cart)) {
        check(physical_cart.header().mapper == steamgb::MapperType::mmm01 &&
                  physical_cart.read(0) == 30 && physical_cart.read(0x4000) == 31,
              "MMM01 identifies and boots the menu header in the last physical bank pair");
        physical_cart.write(0, 0x40);
        check(physical_cart.read(0) == 0 && physical_cart.read(0x4000) == 1,
              "MMM01 physical-order ROM maps the first game when locked");
    }
    std::filesystem::remove(physical);

    const auto path = make_rom("mmm01-menu-first", 0x0D, 4, 4);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        check(cart.read(0) == 0 && cart.read(0x4000) == 1,
              "MMM01 boots the menu from a menu-first dump");
        cart.write(0x2000, 0x10); // Select a 256 KiB game in the upper half.
        cart.write(0x6000, 0x20); // Lock low bank bit 4.
        cart.write(0x4000, 0x04); // Select the upper group of RAM banks.
        cart.write(0x0000, 0x4A); // Lock extended registers and map the game.
        check(cart.read(0) == 18 && cart.read(0x4000) == 19,
              "MMM01 maps the selected game's fixed and zero-remapped bank");
        cart.write(0x2000, 2);
        check(cart.read(0x4000) == 20, "MMM01 ROM bank mask survives a game write");
        cart.write(0x4000, 2);
        cart.write(0xA000, 0x55);
        check(cart.ram()[4 * 0x2000] == 0x55, "MMM01 simple mode masks the game RAM bank");
        cart.write(0x6000, 1);
        cart.write(0xA000, 0x77);
        check(cart.ram()[6 * 0x2000] == 0x77, "MMM01 advanced mode banks within the game");
        cart.write(0x0000, 0);
        check(cart.read(0) == 18 && cart.read(0xA000) == 0xFF,
              "MMM01 mapping stays locked when RAM is disabled");
    }
    std::filesystem::remove(path);
}

void test_simple_multicarts() {
    const auto path = make_rom("32k-multicarts", 0, 3, 0);
    steamgb::Cartridge cart;
    std::string error;
    check(!steamgb::Cartridge::load(path, cart, error), "Oversized type-00 image is not guessed");
    if (load_cartridge(path, cart, steamgb::MapperOverride::m161)) {
        cart.write(0x4000, 3);
        check(cart.read(0) == 6 && cart.read(0x4000) == 7, "M161 maps both halves together");
        cart.write(0, 2);
        check(cart.read(0) == 6, "M161 locks on the first write");
    }
    if (load_cartridge(path, cart, steamgb::MapperOverride::wisdom_tree)) {
        cart.write(0x4003, 0);
        check(cart.read(0) == 6 && cart.read(0x4000) == 7, "Wisdom Tree uses the write address");
        cart.write(0x4201, 3);
        check(cart.read(0) == 2, "Wisdom Tree can switch more than once");
    }
    std::filesystem::remove(path);
}

void test_huc1() {
    const auto path = make_rom("huc1", 0xFF, 5, 3);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        cart.write(0x2000, 0x7F);
        check(cart.read(0x4000) == 0x3F, "HuC1 uses six ROM bank bits");
        cart.write(0x4000, 2);
        cart.write(0xA123, 0x33);
        cart.write(0, 0x0E);
        check(cart.read(0xA123) == 0xC0, "HuC1 IR has a dark default");
        cart.write(0xA123, 1);
        cart.set_infrared_input(true);
        check(cart.infrared_emitting() && cart.read(0xBFFF) == 0xC1,
              "HuC1 IR input and transmitter are separate");
        cart.write(0xA000, 0);
        cart.write(0, 0);
        check(!cart.infrared_emitting() && cart.read(0xA123) == 0x33,
              "Returning to SRAM mode recovers the bank contents");
    }
    std::filesystem::remove(path);
}

void shift_eeprom(steamgb::Cartridge& cart, unsigned value, int bits) {
    for (int bit = bits - 1; bit >= 0; --bit) {
        const auto pins = static_cast<std::uint8_t>(0x80U | (((value >> bit) & 1U) << 1U));
        cart.write(0xA080, pins);
        cart.write(0xA080, pins | 0x40U);
    }
}

void eeprom_command(steamgb::Cartridge& cart, unsigned opcode, unsigned address) {
    cart.write(0xA080, 0);
    shift_eeprom(cart, 0x400U | (opcode << 8U) | address, 11);
}

unsigned read_eeprom_word(steamgb::Cartridge& cart) {
    unsigned word = 0;
    for (unsigned bit = 0; bit < 16; ++bit) {
        shift_eeprom(cart, 0, 1);
        word = (word << 1U) | (cart.read(0xA080) & 1U);
    }
    return word;
}

void test_mbc7() {
    const auto path = make_rom("mbc7", 0x22, 3, 0);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        check(cart.header().ram_size == 256 && cart.header().battery_backed,
              "MBC7 detects internal EEPROM without header RAM");
        cart.write(0, 0x0A);
        check(cart.read(0xA060) == 0xFF, "MBC7 requires both register enables");
        cart.write(0x4000, 0x48);
        check(cart.rumble_active() && cart.read(0xA060) == 0, "MBC7 rumble and enable bits");
        cart.set_accelerometer(0x8123, 0x8456);
        cart.write(0xA010, 0xAA);
        check(cart.read(0xA020) == 0, "MBC7 refuses an unarmed sensor latch");
        cart.write(0xA000, 0x55);
        cart.write(0xA010, 0xAA);
        check(cart.read(0xA32F) == 0x23 && cart.read(0xA050) == 0x84,
              "MBC7 latches and aliases raw accelerometer values");

        eeprom_command(cart, 1, 0x56);
        shift_eeprom(cart, 0x1234, 16);
        cart.write(0xA080, 0);
        cart.tick(100'000);
        eeprom_command(cart, 2, 0x56);
        check(read_eeprom_word(cart) == 0xFFFF, "MBC7 powers up with EEPROM writes disabled");
        eeprom_command(cart, 0, 0xC0); // EWEN
        eeprom_command(cart, 1, 0xD6); // WRITE; highest address bit is ignored.
        shift_eeprom(cart, 0x1234, 16);
        cart.write(0xA080, 0);
        cart.write(0xA080, 0x80);
        check((cart.read(0xA080) & 1U) == 0, "MBC7 EEPROM reports busy during programming");
        cart.tick(100'000);
        check((cart.read(0xA080) & 1U) == 1, "MBC7 EEPROM becomes ready after ticking");
        eeprom_command(cart, 2, 0x56);
        check((cart.read(0xA080) & 1U) == 0, "MBC7 READ exposes the Microwire dummy bit");
        check(read_eeprom_word(cart) == 0x1234 && read_eeprom_word(cart) == 0xFFFF,
              "MBC7 EEPROM reads MSB-first and continues into the next word");
        const auto saved = cart.battery_data();
        steamgb::Cartridge restored;
        if (load_cartridge(path, restored)) {
            check(restored.restore_battery_data(saved), "MBC7 EEPROM battery data restores");
            restored.write(0, 0x0A);
            restored.write(0x4000, 0x40);
            eeprom_command(restored, 2, 0x56);
            check(read_eeprom_word(restored) == 0x1234, "Battery restore reaches the Microwire read path");
        }
    }
    std::filesystem::remove(path);
}

void flash_command(steamgb::Cartridge& cart, std::uint8_t command) {
    cart.write(0x2000, 2);
    cart.write(0x3000, 1);
    cart.write(0x5555, 0xAA);
    cart.write(0x6AAA, 0x55);
    cart.write(0x5555, command);
}

void test_huc3() {
    const auto path = make_rom("huc3", 0xFE, 3, 3);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        cart.write(0, 0x0A);
        cart.write(0xA123, 0x37);
        cart.write(0, 0);
        cart.write(0xA123, 0);
        check(cart.read(0xA123) == 0x37, "HuC3 mode zero reads but does not write SRAM");
        const auto command = [](steamgb::Cartridge& device, std::uint8_t value) {
            device.write(0, 0x0B);
            device.write(0xA000, value);
            device.write(0, 0x0D);
            device.write(0xBFFF, 0xFE);
            device.write(0, 0x0C);
            return device.read(0xA000);
        };
        check(command(cart, 0x62) == 0xE1, "HuC3 executes an RTC status request through the semaphore");
        command(cart, 0x40);
        command(cart, 0x50);
        command(cart, 0x37); // Set the low minute nibble in the transfer area.
        command(cart, 0x61);
        cart.advance_rtc_seconds(59);
        const auto saved = cart.battery_data();
        steamgb::Cartridge restored;
        if (load_cartridge(path, restored)) {
            check(restored.restore_battery_data(saved), "HuC3 restores RTC mailbox and SRAM data");
            restored.tick(4'194'304);
            command(restored, 0x60);
            command(restored, 0x40);
            command(restored, 0x50);
            check(command(restored, 0x10) == 0x98, "HuC3 RTC retains sub-minute time across reloads");
            restored.write(0, 0x0E);
            restored.set_infrared_input(true);
            restored.write(0xA000, 1);
            check(restored.infrared_emitting() && (restored.read(0xA123) & 1U),
                  "HuC3 IR is routed independently of the RTC mailbox");
        }
    }
    std::filesystem::remove(path);
}

void test_pocket_camera() {
    const auto path = make_rom("pocket-camera", 0xFC, 3, 0);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        check(cart.ram().size() == 128 * 1024, "Pocket Camera provides all 16 SRAM banks");
        cart.write(0xA100, 0);
        check(cart.read(0xA100) == 0xFF, "Pocket Camera SRAM writes start disabled");
        cart.write(0x4000, 0x10);
        steamgb::Cartridge::CameraFrame image{};
        image[0] = 128;
        cart.set_camera_frame(image);
        cart.write(0xA081, 0x80);
        cart.write(0xA086, 20);
        cart.write(0xA087, 100);
        cart.write(0xA088, 200);
        cart.write(0xA080, 1);
        const unsigned capture_cycles = 32446U * 4;
        cart.tick(capture_cycles / 2 - 1, true);
        check(cart.read(0xA000) == 1 && cart.read(0xA081) == 0,
              "Pocket Camera mirrors busy and its configuration is write-only");
        cart.write(0x4000, 0);
        check(cart.read(0xA100) == 0, "Pocket Camera SRAM reads are blocked during capture");
        cart.write(0x4000, 0x10);
        cart.write(0xA000, 0);
        cart.tick(100);
        cart.write(0xA000, 1);
        cart.tick(1, true);
        check(cart.read(0xA000) == 0, "Pocket Camera resumes paused capture and clocks with PHI");
        cart.write(0x4000, 0);
        check(cart.read(0xA100) == 0x88 && cart.read(0xA101) == 0x08,
              "Pocket Camera applies thresholds and writes packed 2bpp tiles in SRAM bank zero");
    }
    std::filesystem::remove(path);
}

void test_tama5() {
    const auto path = make_rom("tama5", 0xFD, 4, 0);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        const auto put = [](steamgb::Cartridge& device, std::uint8_t reg, std::uint8_t value) {
            device.write(0xA001, reg);
            device.write(0xA000, value);
        };
        const auto command = [&](steamgb::Cartridge& device, std::uint8_t value) {
            put(device, 6, value >> 4U);
            put(device, 7, value & 0xFU);
        };
        check(cart.read(0xA000) == 0xF0, "TAMA5 powers on locked");
        cart.write(0xA001, 0x0A);
        check(cart.read(0xA000) == 0xF1, "TAMA5 nibble-port unlock acknowledges readiness");
        put(cart, 0, 5);
        put(cart, 1, 1);
        check(cart.read(0x4000) == 21, "TAMA5 ROM bank is assembled from two registers");
        put(cart, 4, 0xA);
        put(cart, 5, 0xB);
        command(cart, 0x1F);
        command(cart, 0x3F);
        cart.write(0xA001, 0xD);
        check(cart.read(0xA000) == 0xFB, "TAMA5 EEPROM read returns the stored high nibble");
        put(cart, 4, 2);
        put(cart, 5, 1);
        command(cart, 0x44); // Set minutes to 12.
        const auto saved = cart.battery_data();
        steamgb::Cartridge restored;
        if (load_cartridge(path, restored)) {
            check(restored.restore_battery_data(saved) && restored.ram().back() == 0xBA,
                  "TAMA5 battery save restores EEPROM and clock pages");
            restored.advance_rtc_seconds(60);
            restored.write(0xA001, 0x0A);
            command(restored, 0x46);
            restored.write(0xA001, 0xC);
            check(restored.read(0xA000) == 0xF3, "TAMA5 minute counter advances after reload");
        }
    }
    std::filesystem::remove(path);
}

void program_flash_page(steamgb::Cartridge& cart, std::uint8_t bank, std::uint8_t value) {
    flash_command(cart, 0xA0);
    cart.write(0x2000, bank);
    for (std::uint16_t i = 0; i < 128; ++i) cart.write(0x4000 + i, value);
    cart.write(0x407F, 0);
}

void test_mbc6() {
    const auto path = make_rom("mbc6", 0x20, 3, 0);
    steamgb::Cartridge cart;
    if (load_cartridge(path, cart)) {
        cart.write(0x2000, 4);
        cart.write(0x3000, 7);
        check(cart.read(0x4000) == 2 && cart.read(0x6000) == 0,
              "MBC6 independently selects two 8 KiB ROM windows");
        cart.write(0x3000, 6);
        check(cart.read(0x4000) == 2 && cart.read(0x6000) == 3,
              "MBC6 can select the adjacent 8 KiB half without changing window A");
        cart.write(0, 0x0A);
        cart.write(0x0400, 3);
        cart.write(0x0800, 7);
        cart.write(0xA000, 0x45);
        cart.write(0xB000, 0x67);
        cart.write(0x0400, 7);
        check(cart.read(0xA000) == 0x67, "MBC6 RAM windows share independent 4 KiB banks");
        cart.write(0x0C00, 1);
        cart.write(0x2800, 8);
        cart.write(0x3800, 8);
        flash_command(cart, 0x90);
        check(cart.read(0x4000) == 0xC2 && cart.read(0x4001) == 0x81,
              "MBC6 unlock sequence reaches the physical flash address and ID");
        cart.write(0x4000, 0xF0);
        program_flash_page(cart, 0, 0x11);
        check((cart.read(0x4000) & 0x90U) == 0x90U, "MBC6 protects sector zero by default");
        cart.write(0x4000, 0xF0);
        check(cart.read(0x4000) == 0xFF, "Protected flash was not modified");
        program_flash_page(cart, 16, 0xF0);
        check((cart.read(0x4000) & 0x80U) == 0, "Flash requires a busy interval after commit");
        cart.tick(100'000);
        check((cart.read(0x4000) & 0x80U) != 0, "MBC6 flash becomes ready");
        cart.write(0x4000, 0xF0);
        check(cart.read(0x4000) == 0xF0 && cart.read(0x407F) == 0xF0 &&
              cart.read(0x4080) == 0xFF, "Programming F0 as data affects exactly one page");
        program_flash_page(cart, 16, 0x0F);
        cart.tick(100'000);
        cart.write(0x4000, 0xF0);
        check(cart.read(0x4000) == 0, "MBC6 programming clears bits without erasing");
        const auto battery = cart.battery_data();
        flash_command(cart, 0x80);
        cart.write(0x5555, 0xAA);
        cart.write(0x6AAA, 0x55);
        cart.write(0x2000, 16);
        cart.write(0x4000, 0x30);
        cart.tick(4'194'304);
        cart.write(0x4000, 0xF0);
        check(cart.read(0x4000) == 0xFF, "MBC6 sector erase restores bits to ones");
        check(cart.restore_battery_data(battery) && cart.read(0x4000) == 0 &&
                  cart.read(0xA000) == 0x67,
              "MBC6 persistent payload restores SRAM and flash");
    }
    std::filesystem::remove(path);
}

void test_mbc1_multicart_banking() {
    constexpr std::size_t bank_count = 64;
    std::vector<std::uint8_t> rom(bank_count * 0x4000U, 0);
    for (std::size_t bank = 0; bank < bank_count; ++bank) {
        const auto offset = bank * 0x4000U;
        rom[offset] = static_cast<std::uint8_t>(bank);
    }
    rom[0x147] = 0x01;
    rom[0x148] = 0x05;
    rom[0x149] = 0x00;
    add_valid_header_logo(rom, 0x10U * 0x4000U);

    const auto path = std::filesystem::temp_directory_path() /
        "steamgb-mbc1-multicart-mapper-test.gb";
    {
        std::ofstream output(path, std::ios::binary);
        output.write(
            reinterpret_cast<const char*>(rom.data()),
            static_cast<std::streamsize>(rom.size())
        );
    }

    steamgb::Cartridge cartridge;
    if (load_cartridge(path, cartridge)) {
        check(cartridge.read(0x4000) == 1,
              "MBC1M starts in ROM bank one");

        cartridge.write(0x4000, 1);
        cartridge.write(0x6000, 1);
        check(cartridge.read(0x0000) == 16,
              "MBC1M mode one maps the upper register to fixed-bank bits 4-5");
        check(cartridge.read(0x4000) == 17,
              "MBC1M maps upper bits to bits 4-5 and low bits to bits 0-3");

        cartridge.write(0x2000, 0x10);
        check(cartridge.read(0x4000) == 16,
              "MBC1M ignores low-register bit four without zero remapping");
        cartridge.write(0x2000, 0x00);
        check(cartridge.read(0x4000) == 17,
              "MBC1M remaps only an all-zero five-bit bank register to one");

        cartridge.write(0x6000, 0);
        check(cartridge.read(0x0000) == 0,
              "MBC1M mode zero keeps the lower ROM window at bank zero");
    }
    std::filesystem::remove(path);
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
    test_mbc30();
    test_mmm01();
    test_simple_multicarts();
    test_huc1();
    test_mbc7();
    test_mbc6();
    test_huc3();
    test_pocket_camera();
    test_tama5();
    test_mbc1_multicart_banking();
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
