// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace steamgb::detail {

class Huc3 {
public:
    std::uint8_t rom_bank{1};
    std::uint8_t ram_bank{};
    std::uint8_t mode{};

    [[nodiscard]] std::uint8_t read_io(bool infrared_input) const noexcept;
    void write_io(std::uint8_t value, bool& infrared_output) noexcept;
    void tick(std::uint32_t cycles) noexcept;
    void advance_seconds(std::uint64_t seconds) noexcept;
    void append_persistent(std::vector<std::uint8_t>& data) const;
    [[nodiscard]] bool restore_persistent(std::span<const std::uint8_t> data) noexcept;

private:
    void execute_command() noexcept;
    [[nodiscard]] unsigned read_counter(std::size_t address) const noexcept;
    void write_counter(std::size_t address, unsigned minutes) noexcept;

    std::array<std::uint8_t, 256> registers_{};
    std::uint32_t minute_cycles_{};
    std::uint8_t command_{};
    std::uint8_t response_{};
    std::uint8_t index_{};
};

} // namespace steamgb::detail
