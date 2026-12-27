#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace steamgb {

enum class MapperType {
    rom_only,
    mbc1,
    mbc2,
    mbc3,
    mbc5,
};

struct CartridgeHeader {
    std::string title;
    std::uint8_t type_code{};
    std::uint8_t rom_size_code{};
    std::uint8_t ram_size_code{};
    std::uint8_t cgb_flag{};
    std::size_t declared_rom_size{};
    std::size_t ram_size{};
    bool header_checksum_valid{};
    bool battery_backed{};
    MapperType mapper{MapperType::rom_only};
    bool rtc_backed{};
};

class Cartridge {
public:
    [[nodiscard]] static bool load(
        const std::filesystem::path& path,
        Cartridge& result,
        std::string& error
    );

    [[nodiscard]] const CartridgeHeader& header() const noexcept;
    [[nodiscard]] std::uint8_t cgb_compatibility_title_checksum() const noexcept;
    [[nodiscard]] std::uint8_t read(std::uint16_t address) const noexcept;
    void write(std::uint16_t address, std::uint8_t value) noexcept;
    void tick(std::uint32_t t_cycles) noexcept;

    [[nodiscard]] const std::vector<std::uint8_t>& ram() const noexcept;
    [[nodiscard]] std::vector<std::uint8_t>& ram() noexcept;
    [[nodiscard]] bool rumble_active() const noexcept;
    [[nodiscard]] std::uint64_t rom_identifier() const noexcept;
    [[nodiscard]] std::vector<std::uint8_t> battery_data() const;
    [[nodiscard]] bool restore_battery_data(std::span<const std::uint8_t> data) noexcept;
    [[nodiscard]] bool import_battery_ram(std::span<const std::uint8_t> data) noexcept;
    void advance_rtc_seconds(std::uint64_t seconds) noexcept;

private:
    CartridgeHeader header_;
    std::vector<std::uint8_t> rom_;
    std::vector<std::uint8_t> ram_;

    bool ram_enabled_{};
    std::uint8_t mbc1_rom_low5_{1};
    std::uint8_t mbc1_bank_high2_{};
    bool mbc1_ram_mode_{};
    bool mbc1_multicart_{};
    std::uint8_t mbc2_rom_bank_{1};
    std::uint8_t mbc3_rom_bank_{1};
    std::uint8_t mbc3_ram_rtc_select_{};
    std::uint16_t mbc5_rom_bank_{1};
    std::uint8_t mbc5_ram_bank_{};
    bool mbc5_rumble_variant_{};
    bool rumble_active_{};
    std::array<std::uint8_t, 5> mbc3_rtc_{};
    std::array<std::uint8_t, 5> mbc3_rtc_latched_{};
    bool mbc3_rtc_latch_valid_{};
    std::uint8_t mbc3_latch_write_{};
    std::uint32_t mbc3_rtc_cycle_remainder_{};

    [[nodiscard]] std::size_t rom_bank_count() const noexcept;
    [[nodiscard]] std::size_t selected_rom_bank(std::uint16_t address) const noexcept;
    [[nodiscard]] std::size_t selected_ram_bank() const noexcept;
};

} // namespace steamgb
