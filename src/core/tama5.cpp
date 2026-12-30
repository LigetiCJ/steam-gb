// SPDX-License-Identifier: Apache-2.0

#include "steamgb/detail/tama5.hpp"

#include <algorithm>

namespace steamgb::detail {
namespace {
constexpr std::uint32_t kCyclesPerSecond = 4'194'304;
constexpr std::array<std::array<std::uint8_t, 13>, 2> kRegisterMasks{{
    {15, 7, 15, 7, 15, 3, 7, 15, 3, 15, 1, 15, 15},
    {0, 0, 15, 7, 15, 3, 7, 15, 3, 0, 1, 3, 0},
}};
constexpr std::array<unsigned, 12> kDaysInMonth{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

unsigned digits(std::span<const std::uint8_t> page, std::size_t index) {
    return page[index] + 10U * page[index + 1];
}

void put_digits(std::span<std::uint8_t> page, std::size_t index, unsigned value) {
    page[index] = value % 10U;
    page[index + 1] = value / 10U;
}
} // namespace

std::uint8_t Tama5::read(std::uint16_t address) const noexcept {
    if (!unlocked_) return (address & 1U) != 0 ? 0xFF : 0xF0;
    if (address != 0xA000U) return 0xFF;
    switch (selector_) {
    case 0xA: return 0xF1;
    case 0xC: return 0xF0U | (data_out_ & 0xFU);
    case 0xD: return 0xF0U | (data_out_ >> 4U);
    default: return 0xFF;
    }
}

void Tama5::write(std::uint16_t address, std::uint8_t value, std::span<std::uint8_t> ram) noexcept {
    value &= 0xFU;
    if (address == 0xA001U) {
        selector_ = value;
        unlocked_ = unlocked_ || value == 0xAU;
    }
    if (address != 0xA000U || !unlocked_) return;
    switch (selector_) {
    case 0: bank_ = (bank_ & 0x10U) | value; break;
    case 1: bank_ = (bank_ & 0xFU) | ((value & 1U) << 4U); break;
    case 4: data_in_ = (data_in_ & 0xF0U) | value; break;
    case 5: data_in_ = (data_in_ & 0xFU) | (value << 4U); break;
    case 6: command_high_ = value << 4U; break;
    case 7: execute(command_high_ | value, ram); break;
    default: break;
    }
}

void Tama5::execute(std::uint8_t command, std::span<std::uint8_t> ram) noexcept {
    if (command < 0x20U) {
        ram[command] = data_in_;
        return;
    }
    if (command < 0x40U) {
        data_out_ = ram[command & 0x1FU];
        return;
    }
    auto& timer = pages_[0];
    switch (command) {
    case 0x40: control_ &= 4U; return;
    case 0x41: control_ |= 8U; put_digits(timer, 0, 0); fraction_ = 0; return;
    case 0x44: timer[2] = data_in_ & 0xFU; timer[3] = (data_in_ >> 4U) & 7U; return;
    case 0x45: timer[4] = data_in_ & 0xFU; timer[5] = (data_in_ >> 4U) & 3U; return;
    case 0x46: data_out_ = timer[2] | (timer[3] << 4U); return;
    case 0x47: data_out_ = timer[4] | (timer[5] << 4U); return;
    case 0x50: control_ &= 8U; return;
    case 0x51: control_ |= 4U; return;
    default: break;
    }
    if ((command & 0xF0U) != 0x80U) return;
    const auto page = (command >> 1U) & 3U;
    const auto index = data_in_ & 0xFU;
    if ((command & 1U) != 0) {
        if (index < 13) data_out_ = pages_[page][index];
        else data_out_ = index == 13 ? (control_ | page) : 0;
    } else if (index < 13) {
        const auto mask = page < 2 ? kRegisterMasks[page][index] : 15U;
        pages_[page][index] = (data_in_ >> 4U) & mask;
    }
}

void Tama5::tick(std::uint32_t cycles) noexcept {
    if ((control_ & 8U) == 0) return;
    const auto total = std::uint64_t{fraction_} + cycles;
    fraction_ = static_cast<std::uint32_t>(total % kCyclesPerSecond);
    advance_seconds(total / kCyclesPerSecond);
}

void Tama5::advance_seconds(std::uint64_t seconds) noexcept {
    if (seconds == 0 || (control_ & 8U) == 0) return;
    auto& timer = pages_[0];
    const bool mode_24h = pages_[1][10] != 0;
    const auto hour = mode_24h ? digits(timer, 4) % 24U :
        (timer[4] + 10U * (timer[5] & 1U)) % 12U + ((timer[5] & 2U) ? 12U : 0U);
    constexpr unsigned seconds_per_day = 24 * 60 * 60;
    const auto time = hour * 3600 + digits(timer, 2) % 60 * 60 + digits(timer, 0) % 60;
    const auto today = time + seconds % seconds_per_day;
    const auto hour_now = today / 3600 % 24U;
    put_digits(timer, 0, today % 60U);
    put_digits(timer, 2, today / 60U % 60U);
    put_digits(timer, 4, mode_24h ? hour_now : hour_now % 12U);
    if (!mode_24h && hour_now >= 12) timer[5] |= 2;
    const auto days = seconds / seconds_per_day + today / seconds_per_day;
    if (days != 0) advance_days(days);
}

void Tama5::advance_days(std::uint64_t days) noexcept {
    auto& timer = pages_[0];
    timer[6] = (timer[6] + days % 7U) % 7U;
    // All date counters, including the independently writable leap phase,
    // repeat every 100 years. Weekday was advanced using the full day count.
    days %= 36'525U;
    auto year = digits(timer, 11) % 100U;
    auto month = std::clamp(digits(timer, 9), 1U, 12U);
    auto day = std::max(digits(timer, 7), 1U);
    auto& leap_phase = pages_[1][11];
    while (days != 0) {
        const auto length = kDaysInMonth[month - 1] + (month == 2 && leap_phase == 0);
        day = std::min(day, length);
        const auto to_next_month = length + 1U - day;
        if (days < to_next_month) {
            day += static_cast<unsigned>(days);
            break;
        }
        days -= to_next_month;
        day = 1;
        if (++month == 13) {
            month = 1;
            year = (year + 1U) % 100U;
            leap_phase = (leap_phase + 1U) & 3U;
        }
    }
    put_digits(timer, 7, day);
    put_digits(timer, 9, month);
    put_digits(timer, 11, year);
}

void Tama5::append_persistent(std::vector<std::uint8_t>& data) const {
    for (const auto& page : pages_) data.insert(data.end(), page.begin(), page.end());
    data.push_back(control_);
    for (unsigned byte = 0; byte < 4; ++byte) {
        data.push_back(static_cast<std::uint8_t>(fraction_ >> (8 * byte)));
    }
}

bool Tama5::restore_persistent(std::span<const std::uint8_t> data) noexcept {
    constexpr std::size_t digits_size = 4 * 13;
    if (data.size() != digits_size + 5 || (data[digits_size] & ~0xCU) != 0) return false;
    auto pages = pages_;
    for (std::size_t page = 0; page < pages.size(); ++page) {
        for (std::size_t i = 0; i < pages[page].size(); ++i) {
            const auto mask = page < 2 ? kRegisterMasks[page][i] : 15U;
            const auto value = data[page * 13 + i];
            if ((value & ~mask) != 0) return false;
            pages[page][i] = value;
        }
    }
    std::uint32_t fraction = 0;
    for (unsigned byte = 0; byte < 4; ++byte) {
        fraction |= std::uint32_t{data[digits_size + 1 + byte]} << (8 * byte);
    }
    if (fraction >= kCyclesPerSecond) return false;
    pages_ = pages;
    control_ = data[digits_size];
    fraction_ = fraction;
    return true;
}

} // namespace steamgb::detail
