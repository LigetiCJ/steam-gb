// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/detail/huc3.hpp"
#include "steamgb/detail/mbc6.hpp"
#include "steamgb/detail/mbc7.hpp"
#include "steamgb/detail/pocket_camera.hpp"
#include "steamgb/detail/tama5.hpp"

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
    mbc30,
    mbc6,
    mbc7,
    mmm01,
    m161,
    huc1,
    huc3,
    pocket_camera,
    tama5,
    wisdom_tree,
};

// Explicit choice for boards that have no unique cartridge type byte.
enum class MapperOverride {
    automatic,
    mbc30,
    m161,
    wisdom_tree,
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
        std::string& error,
        MapperOverride mapper_override = MapperOverride::automatic
    );

    [[nodiscard]] const CartridgeHeader& header() const noexcept;
    [[nodiscard]] std::uint8_t cgb_compatibility_title_checksum() const noexcept;
    [[nodiscard]] std::uint8_t read(std::uint16_t address) const noexcept;
    void write(std::uint16_t address, std::uint8_t value) noexcept;
    void tick(std::uint32_t t_cycles, bool double_speed = false) noexcept;

    [[nodiscard]] const std::vector<std::uint8_t>& ram() const noexcept;
    [[nodiscard]] std::vector<std::uint8_t>& ram() noexcept;
    [[nodiscard]] bool rumble_active() const noexcept;
    [[nodiscard]] bool infrared_emitting() const noexcept { return infrared_emitting_; }
    void set_infrared_input(bool light) noexcept { infrared_input_ = light; }
    void set_accelerometer(std::uint16_t x, std::uint16_t y) noexcept { mbc7_.set_sensor(x, y); }
    using CameraFrame = detail::PocketCamera::Frame;
    void set_camera_frame(const CameraFrame& frame) { camera_.set_frame(frame); }
    [[nodiscard]] std::uint64_t rom_identifier() const noexcept;
    [[nodiscard]] std::span<const std::uint8_t> rom_image() const noexcept { return rom_; }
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
    struct Mmm01 {
        std::uint8_t rom_low{};
        std::uint8_t rom_mid{};
        std::uint8_t rom_high{};
        std::uint8_t rom_mask{};
        std::uint8_t ram_low{};
        std::uint8_t ram_high{};
        std::uint8_t ram_mask{};
        bool mapped{};
        bool multiplex{};
        bool banking_mode{};
        bool mode_locked{};
    } mmm01_;
    std::uint8_t multicart_bank_{};
    bool multicart_bank_locked_{};
    std::uint8_t huc1_rom_bank_{1};
    std::uint8_t huc1_ram_bank_{};
    bool huc1_ir_mode_{};
    bool infrared_input_{};
    bool infrared_emitting_{};
    detail::Mbc7 mbc7_;
    detail::Mbc6 mbc6_;
    detail::Huc3 huc3_;
    detail::PocketCamera camera_;
    detail::Tama5 tama5_;

    void write_mmm01(std::uint16_t address, std::uint8_t value) noexcept;
    [[nodiscard]] bool ram_accessible() const noexcept;
    [[nodiscard]] std::size_t rom_bank_count() const noexcept;
    [[nodiscard]] std::size_t selected_rom_bank(std::uint16_t address) const noexcept;
    [[nodiscard]] std::size_t selected_ram_bank() const noexcept;
};

} // namespace steamgb
