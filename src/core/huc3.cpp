// SPDX-License-Identifier: Apache-2.0

#include "steamgb/detail/huc3.hpp"

#include <algorithm>

namespace steamgb::detail {
namespace {
constexpr unsigned kMinutesPerDay = 1440;
constexpr unsigned kClockPeriod = 4096 * kMinutesPerDay;
constexpr std::uint32_t kCyclesPerSecond = 4'194'304;
constexpr std::uint32_t kCyclesPerMinute = 60 * kCyclesPerSecond;
constexpr std::size_t kClock = 0x10;
constexpr std::size_t kEvent = 0x58;
} // namespace

std::uint8_t Huc3::read_io(bool infrared_input) const noexcept {
    switch (mode) {
    case 0xC: return 0x80U | (command_ & 0x70U) | response_;
    case 0xD: return 0x81U;
    case 0xE: return infrared_input ? 0xC1U : 0xC0U;
    default: return 0xFFU;
    }
}

void Huc3::write_io(std::uint8_t value, bool& infrared_output) noexcept {
    if (mode == 0xB) command_ = value & 0x7FU;
    if (mode == 0xD && (value & 1U) == 0) execute_command();
    if (mode == 0xE) infrared_output = (value & 1U) != 0;
}

void Huc3::execute_command() noexcept {
    const auto argument = static_cast<std::uint8_t>(command_ & 0xFU);
    switch (command_ >> 4U) {
    case 1: response_ = registers_[index_++]; break;
    case 3: registers_[index_++] = argument; break;
    case 4: index_ = (index_ & 0xF0U) | argument; break;
    case 5: index_ = (index_ & 0x0FU) | (argument << 4U); break;
    case 6:
        switch (argument) {
        case 0:
            std::copy_n(registers_.begin() + kClock, 6, registers_.begin());
            break;
        case 1: {
            const auto now = read_counter(0) % kClockPeriod;
            const auto remaining = (read_counter(kEvent) + kClockPeriod -
                                    read_counter(kClock) % kClockPeriod) % kClockPeriod;
            write_counter(kClock, now);
            write_counter(kEvent, (now + remaining) % kClockPeriod);
            minute_cycles_ = 0;
            break;
        }
        case 2: response_ = 1; break;
        default: break;
        }
        break;
    default: break;
    }
}

unsigned Huc3::read_counter(std::size_t address) const noexcept {
    const auto field = [&](std::size_t start) {
        return registers_[start] | (registers_[start + 1] << 4U) |
               (registers_[start + 2] << 8U);
    };
    return field(address) + field(address + 3) * kMinutesPerDay;
}

void Huc3::write_counter(std::size_t address, unsigned minutes) noexcept {
    const auto put = [&](std::size_t start, unsigned value) {
        for (unsigned digit = 0; digit < 3; ++digit) {
            registers_[start + digit] = (value >> (4 * digit)) & 0xFU;
        }
    };
    put(address, minutes % kMinutesPerDay);
    put(address + 3, minutes / kMinutesPerDay);
}

void Huc3::tick(std::uint32_t cycles) noexcept {
    const auto total = std::uint64_t{minute_cycles_} + cycles;
    minute_cycles_ = static_cast<std::uint32_t>(total % kCyclesPerMinute);
    if (total >= kCyclesPerMinute) {
        write_counter(kClock, (read_counter(kClock) + total / kCyclesPerMinute) % kClockPeriod);
    }
}

void Huc3::advance_seconds(std::uint64_t seconds) noexcept {
    const auto minutes = (seconds / 60) % kClockPeriod;
    if (minutes != 0) write_counter(kClock, (read_counter(kClock) + minutes) % kClockPeriod);
    tick(static_cast<std::uint32_t>(seconds % 60) * kCyclesPerSecond);
}

void Huc3::append_persistent(std::vector<std::uint8_t>& data) const {
    data.insert(data.end(), registers_.begin(), registers_.end());
    for (unsigned byte = 0; byte < 4; ++byte) {
        data.push_back(static_cast<std::uint8_t>(minute_cycles_ >> (8 * byte)));
    }
}

bool Huc3::restore_persistent(std::span<const std::uint8_t> data) noexcept {
    if (data.size() != registers_.size() + 4) return false;
    const auto nibbles = data.first(registers_.size());
    if (!std::all_of(nibbles.begin(), nibbles.end(), [](auto value) { return value < 16; })) {
        return false;
    }
    std::uint32_t cycles = 0;
    for (unsigned byte = 0; byte < 4; ++byte) {
        cycles |= std::uint32_t{data[registers_.size() + byte]} << (8 * byte);
    }
    if (cycles >= kCyclesPerMinute) return false;
    std::copy(nibbles.begin(), nibbles.end(), registers_.begin());
    minute_cycles_ = cycles;
    return true;
}

} // namespace steamgb::detail
