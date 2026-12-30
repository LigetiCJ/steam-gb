// SPDX-License-Identifier: Apache-2.0

#include "steamgb/battery_save.hpp"
#include "steamgb/cartridge.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct TestDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("steamgb-battery-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    TestDirectory() {
        check(std::filesystem::create_directory(path), "Cannot create save test directory");
    }

    ~TestDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

void write_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    output.close();
    check(static_cast<bool>(output), "Cannot write test fixture");
}

steamgb::Cartridge load(const std::filesystem::path& path) {
    steamgb::Cartridge cartridge;
    std::string error;
    const bool ok = steamgb::Cartridge::load(path, cartridge, error);
    check(ok, "Cannot load test ROM: " + error);
    return cartridge;
}

void test_battery_session(const std::filesystem::path& root) {
    std::vector<std::uint8_t> rom(0x8000, 0);
    rom[0x147] = 0x10; // MBC3 + RTC + RAM + battery.
    rom[0x149] = 0x02;
    const auto rom_path = root / "test.gb";
    write_bytes(rom_path, rom);
    auto cartridge = load(rom_path);
    std::string error;
    std::filesystem::path save_path;
    std::vector<std::uint8_t> saved;
    {
        steamgb::BatterySave save(cartridge);
        check(save.open(root, error), "Could not open fresh save");
        save_path = save.path();
        steamgb::BatterySave competing_session(cartridge);
        check(!competing_session.open(root, error), "Second writer took the save lock");
        cartridge.write(0x0000, 0x0A);
        cartridge.write(0xA013, 0x4C);
        cartridge.write(0x4000, 0x08);
        cartridge.write(0xA000, 23);
        cartridge.tick(2'097'152);
        cartridge.write(0x4000, 0x0C);
        cartridge.write(0xA000, 0x40); // Halt, leaving a half-second pending.
        saved = cartridge.battery_data();
        check(save.flush(error), "Could not flush first save");
    }

    auto reloaded = load(rom_path);
    std::filesystem::path recovery;
    {
        steamgb::BatterySave save(reloaded);
        check(save.open(root, error), "Could not reopen written save");
        check(reloaded.battery_data() == saved, "RAM or halted RTC state did not round-trip");
        const auto raw_path = root / "raw.sav";
        write_bytes(raw_path, std::vector<std::uint8_t>(1, 0x55));
        check(!save.import_ram(raw_path, true, error), "Accepted truncated raw save");
        check(reloaded.battery_data() == saved, "Rejected import changed cartridge state");
        write_bytes(raw_path, std::vector<std::uint8_t>(0x2000, 0xA5));
        check(!save.import_ram(raw_path, false, error), "Import replaced data without permission");
        check(save.import_ram(raw_path, true, error), "Could not import raw RAM");
        check(std::filesystem::exists(save_path.parent_path() / "battery-before-import.sgb"),
              "Replacement did not back up the existing save");
        const auto imported = reloaded.battery_data();
        check(imported[0x13] == 0xA5 && imported[0x2000] == 23,
              "Raw import did not replace RAM or unexpectedly changed RTC");
        write_bytes(save_path, {1, 2, 3});
        reloaded.write(0x0000, 0x0A);
        reloaded.write(0xA013, 0xCC);
        check(!save.flush(error) && std::filesystem::file_size(save_path) == 3,
               "Autosave overwrote a save externally changed during the session");
        recovery = save.preserve_unsaved(error);
        check(!recovery.empty() && std::filesystem::file_size(save_path) == 3,
              "Conflict recovery did not preserve the canonical save");
    }

    auto fresh = load(rom_path);
    {
        steamgb::BatterySave corrupt(fresh);
        check(!corrupt.open(root, error), "Accepted a malformed battery file");
        check(!corrupt.flush(error) && std::filesystem::file_size(save_path) == 3,
              "Failed load allowed overwriting an existing save");
    }
    // Move the damaged copy aside, then recover the complete cartridge data.
    std::filesystem::rename(save_path, root / "damaged.sgb");
    steamgb::BatterySave restored(fresh);
    check(restored.open(root, error) && restored.import_battery(recovery, false, error),
          "A compatible full cartridge save could not be restored");
    const auto recovered = fresh.battery_data();
    check(recovered[0x13] == 0xCC && recovered[0x2000] == 23,
          "Complete recovery did not restore both SRAM and halted RTC");
    check(!restored.import_battery(recovery, false, error),
          "Complete save import replaced data without permission");
    check(restored.import_battery(recovery, true, error), "Explicit complete save replacement failed");

    rom[0x400] = 1;
    const auto other_rom = root / "other.gb";
    write_bytes(other_rom, rom);
    auto different = load(other_rom);
    steamgb::BatterySave other_save(different);
    check(other_save.open(root, error) && !other_save.import_battery(recovery, true, error),
          "A different ROM accepted the cartridge save");
}

} // namespace

int main() {
    try {
        const TestDirectory directory;
        test_battery_session(directory.path);
    } catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
