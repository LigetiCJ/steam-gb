// SPDX-License-Identifier: Apache-2.0

#include "steamgb/detail/pocket_camera.hpp"

#include <algorithm>

namespace steamgb::detail {

std::uint8_t PocketCamera::read_register(std::uint16_t address) const noexcept {
    return (address & 0x7FU) == 0 ? registers_[0] : 0;
}

void PocketCamera::write_register(std::uint16_t address, std::uint8_t value) noexcept {
    const auto index = address & 0x7FU;
    if (index >= registers_.size()) return;
    if (index != 0) {
        registers_[index] = value;
        return;
    }
    registers_[0] = value & 7U;
    if (busy() && cycles_left_ == 0) {
        const auto exposure = (registers_[2] << 8U) | registers_[3];
        const auto readout_penalty = (registers_[1] & 0x80U) != 0 ? 0U : 512U;
        cycles_left_ = 4 * (32446U + readout_penalty + 16U * exposure);
        latch_image();
    }
}

void PocketCamera::latch_image() noexcept {
    // Input represents the sensor's processed luminance, ahead of the
    // controller's threshold matrix. Analog gain and edge modes are separate.
    tiles_.fill(0);
    for (std::size_t y = 0; y < kHeight; ++y) {
        for (std::size_t x = 0; x < kWidth; ++x) {
            const auto sample = frame_[y * kWidth + x];
            const auto luminance = (registers_[4] & 8U) != 0 ? 255 - sample : sample;
            const auto matrix = 6 + 3 * ((y % 4) * 4 + x % 4);
            const auto shade = luminance < registers_[matrix] ? 3U :
                               luminance < registers_[matrix + 1] ? 2U :
                               luminance < registers_[matrix + 2] ? 1U : 0U;
            const auto row = ((y / 8) * (kWidth / 8) + x / 8) * 16 + (y % 8) * 2;
            const auto bit = 7 - x % 8;
            tiles_[row] |= (shade & 1U) << bit;
            tiles_[row + 1] |= (shade >> 1U) << bit;
        }
    }
}

void PocketCamera::tick(std::uint64_t cycles, std::span<std::uint8_t> ram) noexcept {
    if (!busy()) return;
    if (cycles < cycles_left_) {
        cycles_left_ -= static_cast<std::uint32_t>(cycles);
        return;
    }
    std::copy(tiles_.begin(), tiles_.end(), ram.begin() + 0x100);
    registers_[0] &= 6U;
    cycles_left_ = 0;
}

} // namespace steamgb::detail
