// SPDX-License-Identifier: Apache-2.0

#include "steamgb/serial.hpp"

#include <utility>

namespace steamgb {
namespace {

constexpr std::uint8_t kStartBit = 0x80;
constexpr std::uint8_t kFastClockBit = 0x02;
constexpr std::uint8_t kInternalClockBit = 0x01;

} // namespace

void SerialPort::reset_post_boot(bool cgb) noexcept {
    cgb_ = cgb;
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
        return control_;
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

    control_ = cgb_ ? static_cast<std::uint8_t>((value & 0x83U) | 0x7CU)
                    : static_cast<std::uint8_t>((value & 0x81U) | 0x7EU);
    if ((control_ & kStartBit) != 0) {
        bits_remaining_ = 8;
        const auto period = cycles_per_bit();
        cycles_to_edge_ = static_cast<std::uint16_t>(period - divider_phase % period);
        transmitted_byte_ = 0;
    } else {
        bits_remaining_ = 0;
        cycles_to_edge_ = 0;
    }
}

bool SerialPort::tick(std::uint32_t t_cycles, ExchangeBit exchange, void* peer) {
    if ((control_ & (kStartBit | kInternalClockBit)) !=
        (kStartBit | kInternalClockBit)) {
        return false;
    }

    while (t_cycles >= cycles_to_edge_) {
        t_cycles -= cycles_to_edge_;
        const bool outgoing = (data_ & 0x80U) != 0;
        shift(exchange ? exchange(peer, outgoing) : true);
        if (bits_remaining_ == 0) {
            complete();
            return true;
        }
        cycles_to_edge_ = cycles_per_bit();
    }
    cycles_to_edge_ = static_cast<std::uint16_t>(cycles_to_edge_ - t_cycles);
    return false;
}

bool SerialPort::external_output_bit() const noexcept {
    const bool listening = (control_ & (kStartBit | kInternalClockBit)) == kStartBit;
    return !listening || (data_ & 0x80U) != 0;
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

std::uint16_t SerialPort::cycles_per_bit() const noexcept {
    return cgb_ && (control_ & kFastClockBit) ? 16 : 512;
}

void SerialPort::shift(bool incoming_bit) noexcept {
    transmitted_byte_ = static_cast<std::uint8_t>(
        (transmitted_byte_ << 1U) | (data_ >> 7U));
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
