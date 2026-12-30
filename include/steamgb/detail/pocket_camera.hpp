// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace steamgb::detail {

class PocketCamera {
public:
    static constexpr std::size_t kWidth = 128;
    static constexpr std::size_t kHeight = 112;
    static constexpr std::size_t kRamBytes = 128 * 1024;
    using Frame = std::array<std::uint8_t, kWidth * kHeight>;

    std::uint8_t rom_bank{1};
    std::uint8_t ram_select{};
    bool ram_write_enabled{};

    [[nodiscard]] bool busy() const noexcept { return (registers_[0] & 1U) != 0; }
    [[nodiscard]] std::uint8_t read_register(std::uint16_t address) const noexcept;
    void write_register(std::uint16_t address, std::uint8_t value) noexcept;
    void tick(std::uint64_t cycles, std::span<std::uint8_t> ram) noexcept;
    void set_frame(const Frame& frame) { frame_ = frame; }

private:
    void latch_image() noexcept;

    std::array<std::uint8_t, 0x36> registers_{};
    Frame frame_ = [] {
        Frame neutral{};
        neutral.fill(128);
        return neutral;
    }();
    std::array<std::uint8_t, kWidth * kHeight / 4> tiles_{};
    std::uint32_t cycles_left_{};
};

} // namespace steamgb::detail
