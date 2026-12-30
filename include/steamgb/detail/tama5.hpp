// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace steamgb::detail {

class Tama5 {
public:
    static constexpr std::size_t kRamBytes = 32;
    [[nodiscard]] std::uint8_t bank() const noexcept { return bank_; }
    [[nodiscard]] std::uint8_t read(std::uint16_t address) const noexcept;
    void write(std::uint16_t address, std::uint8_t value, std::span<std::uint8_t> ram) noexcept;
    void tick(std::uint32_t cycles) noexcept;
    void advance_seconds(std::uint64_t seconds) noexcept;
    void append_persistent(std::vector<std::uint8_t>& data) const;
    [[nodiscard]] bool restore_persistent(std::span<const std::uint8_t> data) noexcept;

private:
    void execute(std::uint8_t command, std::span<std::uint8_t> ram) noexcept;
    void advance_days(std::uint64_t days) noexcept;

    std::array<std::array<std::uint8_t, 13>, 4> pages_{{
        {0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0},
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0}, {}, {}
    }};
    std::uint32_t fraction_{};
    std::uint8_t control_{8};
    std::uint8_t selector_{};
    std::uint8_t bank_{1};
    std::uint8_t data_in_{};
    std::uint8_t data_out_{};
    std::uint8_t command_high_{};
    bool unlocked_{};
};

} // namespace steamgb::detail
