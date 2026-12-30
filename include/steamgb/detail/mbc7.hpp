// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace steamgb::detail {

// MBC7's deterministic sensor latches and 93LC56 in 128 x 16-bit mode.
// The backing bytes are owned by Cartridge so existing battery saves work.
class Mbc7 {
public:
    static constexpr std::size_t kStorageBytes = 256;
    [[nodiscard]] std::uint8_t read(std::uint16_t address) const noexcept;
    void write(std::uint16_t address, std::uint8_t value,
               std::span<const std::uint8_t> eeprom) noexcept;
    void tick(std::uint32_t cycles, std::span<std::uint8_t> eeprom) noexcept;
    void set_sensor(std::uint16_t x, std::uint16_t y) noexcept {
        sensor_x_ = x;
        sensor_y_ = y;
    }
    [[nodiscard]] std::uint8_t bank() const noexcept { return bank_; }
    [[nodiscard]] bool rumbling() const noexcept { return rumbling_; }

private:
    enum class Phase : std::uint8_t { start, command, read, data, done };
    enum class Program : std::uint8_t { none, word, all };

    void clock_bit(bool input, std::span<const std::uint8_t> eeprom) noexcept;
    void decode_command() noexcept;
    void begin_program(Program operation, std::uint16_t data) noexcept;

    std::uint16_t sensor_x_{0x81D0};
    std::uint16_t sensor_y_{0x81D0};
    std::uint16_t latched_x_{0x8000};
    std::uint16_t latched_y_{0x8000};
    std::uint8_t bank_{1};
    bool ram_enabled_{};
    bool registers_enabled_{};
    bool rumbling_{};
    bool sensor_armed_{};

    Phase phase_{Phase::start};
    Program program_{Program::none};
    std::uint32_t busy_cycles_{};
    std::uint16_t program_data_{};
    std::uint16_t shift_{};
    std::uint8_t address_{};
    std::uint8_t bits_{};
    std::uint8_t pins_{};
    bool data_out_{true};
    bool write_enabled_{};
};

} // namespace steamgb::detail
