// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace steamgb {

class Cartridge;

/// Owns the per-ROM save lock for one runtime session.
class BatterySave final {
public:
    explicit BatterySave(Cartridge& cartridge) noexcept : cartridge_(cartridge) {}
    ~BatterySave();
    BatterySave(const BatterySave&) = delete;
    BatterySave& operator=(const BatterySave&) = delete;

    [[nodiscard]] bool open(const std::filesystem::path& root, std::string& error);
    [[nodiscard]] bool import_ram(const std::filesystem::path& source,
                                  bool replace, std::string& error);
    [[nodiscard]] bool import_battery(const std::filesystem::path& source,
                                      bool replace, std::string& error);
    [[nodiscard]] bool flush(std::string& error);
    /// Preserve dirty cartridge data without touching the canonical save.
    [[nodiscard]] std::filesystem::path preserve_unsaved(std::string& error) const;
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    Cartridge& cartridge_;
    std::filesystem::path path_;
    std::vector<std::uint8_t> last_data_;
    std::vector<std::uint8_t> last_file_;
    std::uint64_t rom_id_{};
    std::uint64_t last_wall_seconds_{};
    std::intptr_t lock_{-1};
    bool loaded_{};

    [[nodiscard]] bool disk_unchanged(std::string& error) const;
    [[nodiscard]] bool backup_before_import(bool replace, std::string& error) const;
};

} // namespace steamgb
