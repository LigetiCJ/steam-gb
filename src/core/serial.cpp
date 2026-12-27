#include "steamgb/serial.hpp"

#include <utility>

namespace steamgb {
namespace {

constexpr std::uint16_t kCyclesPerBit = 512;
constexpr std::uint8_t kStartBit = 0x80;
constexpr std::uint8_t kInternalClockBit = 0x01;

} // namespace

void SerialPort::reset_post_boot(bool cgb) noexcept {
    data_ = 0;
    control_ = static_cast<std::uint8_t>(cgb ? 0x7FU : 0x7EU);
    bits_remaining_ = 0;
    cycles_to_edge_ = 0;
    transmitted_byte_ = 0;
    output_.clear();
}

std::uint8_t SerialPort::read(std::uint16_t address) const noexcept {
    if (address == 0xFF01U) {
        return data_;
    }
    if (address == 0xFF02U) {
        // SC bits 1-6 are unused and read high on DMG.
        return static_cast<std::uint8_t>(0x7EU | control_);
    }
    return 0xFF;
}

void SerialPort::write(
    std::uint16_t address,
    std::uint8_t value,
    std::uint16_t divider_phase
) noexcept {
    if (address == 0xFF01U) {
        data_ = value;
        return;
    }
    if (address != 0xFF02U) {
        return;
    }

    control_ = static_cast<std::uint8_t>((value & 0x81U) | 0x7EU);
    if ((control_ & kStartBit) != 0) {
        bits_remaining_ = 8;
        const auto phase = static_cast<std::uint16_t>(divider_phase & 0x01FFU);
        cycles_to_edge_ = static_cast<std::uint16_t>(kCyclesPerBit - phase);
        transmitted_byte_ = data_;
    } else {
        bits_remaining_ = 0;
        cycles_to_edge_ = 0;
    }
}

bool SerialPort::tick(std::uint32_t t_cycles) {
    if ((control_ & (kStartBit | kInternalClockBit)) !=
        (kStartBit | kInternalClockBit)) {
        return false;
    }

    while (t_cycles >= cycles_to_edge_) {
        t_cycles -= cycles_to_edge_;
        shift(true);
        if (bits_remaining_ == 0) {
            complete();
            return true;
        }
        cycles_to_edge_ = kCyclesPerBit;
    }
    cycles_to_edge_ = static_cast<std::uint16_t>(cycles_to_edge_ - t_cycles);
    return false;
}

bool SerialPort::clock_external(bool incoming_bit) {
    if ((control_ & kStartBit) == 0 ||
        (control_ & kInternalClockBit) != 0) {
        return false;
    }
    shift(incoming_bit);
    if (bits_remaining_ == 0) {
        complete();
        return true;
    }
    return false;
}

std::vector<std::uint8_t> SerialPort::take_output() {
    auto result = std::move(output_);
    output_.clear();
    return result;
}

void SerialPort::shift(bool incoming_bit) noexcept {
    data_ = static_cast<std::uint8_t>(
        (static_cast<std::uint16_t>(data_) << 1U) |
        static_cast<std::uint8_t>(incoming_bit)
    );
    --bits_remaining_;
}

void SerialPort::complete() {
    control_ &= static_cast<std::uint8_t>(~kStartBit);
    cycles_to_edge_ = 0;
    output_.push_back(transmitted_byte_);
}

} // namespace steamgb
