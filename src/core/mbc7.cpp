// SPDX-License-Identifier: Apache-2.0

#include "steamgb/detail/mbc7.hpp"

namespace steamgb::detail {
namespace {

constexpr std::uint8_t kSelect = 0x80;
constexpr std::uint8_t kClock = 0x40;
constexpr std::uint8_t kDataIn = 0x02;
// Typical self-timed write cycle, expressed in base (4.194 MHz) ticks.
constexpr std::uint32_t kProgramCycles = 4'194'304U / 200U;

} // namespace

std::uint8_t Mbc7::read(std::uint16_t address) const noexcept {
    if (!ram_enabled_ || !registers_enabled_ || address < 0xA000U || address >= 0xB000U) {
        return 0xFF;
    }
    switch (address & 0xF0U) {
    case 0x20: return static_cast<std::uint8_t>(latched_x_);
    case 0x30: return static_cast<std::uint8_t>(latched_x_ >> 8U);
    case 0x40: return static_cast<std::uint8_t>(latched_y_);
    case 0x50: return static_cast<std::uint8_t>(latched_y_ >> 8U);
    case 0x60: return 0;
    case 0x80: return static_cast<std::uint8_t>(pins_ | (data_out_ ? 1U : 0U));
    default: return 0xFF;
    }
}

void Mbc7::write(std::uint16_t address, std::uint8_t value,
                 std::span<const std::uint8_t> eeprom) noexcept {
    if (address < 0x2000U) {
        ram_enabled_ = (value & 0x0FU) == 0x0AU;
    } else if (address < 0x4000U) {
        bank_ = value & 0x7FU;
    } else if (address < 0x6000U) {
        registers_enabled_ = (value & 0x40U) != 0;
        rumbling_ = (value & 0x08U) != 0;
    } else if (address >= 0xA000U && address < 0xB000U &&
               ram_enabled_ && registers_enabled_) {
        switch (address & 0xF0U) {
        case 0x00:
            if (value == 0x55U) {
                latched_x_ = latched_y_ = 0x8000;
                sensor_armed_ = true;
            }
            break;
        case 0x10:
            if (value == 0xAAU && sensor_armed_) {
                latched_x_ = sensor_x_;
                latched_y_ = sensor_y_;
                sensor_armed_ = false;
            }
            break;
        case 0x80: {
            const auto previous_pins = pins_;
            pins_ = value & (kSelect | kClock | kDataIn);
            if ((pins_ & kSelect) == 0) {
                // A completed program command starts its internal write
                // when CS goes low. Incomplete commands are discarded.
                if (program_ != Program::none && busy_cycles_ == 0) {
                    busy_cycles_ = kProgramCycles;
                }
                phase_ = Phase::start;
                data_out_ = true;
            } else if (busy_cycles_ != 0) {
                data_out_ = false;
            } else if ((previous_pins & kClock) == 0 && (pins_ & kClock) != 0) {
                clock_bit((pins_ & kDataIn) != 0, eeprom);
            }
            break;
        }
        default:
            break;
        }
    }
}

void Mbc7::clock_bit(bool input, std::span<const std::uint8_t> eeprom) noexcept {
    switch (phase_) {
    case Phase::start:
        if (input) {
            phase_ = Phase::command;
            shift_ = 0;
            bits_ = 0;
        }
        break;
    case Phase::command:
        shift_ = static_cast<std::uint16_t>((shift_ << 1U) | input);
        if (++bits_ == 10) decode_command(); // Two opcode bits and eight address bits.
        break;
    case Phase::read:
        // Sequential reads continue at the next address while CS stays high.
        data_out_ = (eeprom[2 * address_ + bits_ / 8U] >> (7U - bits_ % 8U)) & 1U;
        if (++bits_ == 16) {
            address_ = (address_ + 1U) & 0x7FU;
            bits_ = 0;
        }
        break;
    case Phase::data:
        shift_ = static_cast<std::uint16_t>((shift_ << 1U) | input);
        if (++bits_ == 16) {
            begin_program(address_ == 0xFFU ? Program::all : Program::word, shift_);
        }
        break;
    case Phase::done:
        break;
    }
}

void Mbc7::decode_command() noexcept {
    address_ = shift_ & 0x7FU;
    bits_ = 0;
    switch (shift_ >> 8U) {
    case 0: // Extended instructions, selected by the first two address bits.
        switch ((shift_ >> 6U) & 3U) {
        case 0: write_enabled_ = false; break; // EWDS
        case 1: address_ = 0xFF; phase_ = Phase::data; shift_ = 0; return; // WRAL
        case 2: begin_program(Program::all, 0xFFFF); return; // ERAL
        case 3: write_enabled_ = true; break; // EWEN
        }
        phase_ = Phase::done;
        break;
    case 1: phase_ = Phase::data; shift_ = 0; break; // WRITE
    case 2: phase_ = Phase::read; data_out_ = false; break; // READ dummy zero
    case 3: begin_program(Program::word, 0xFFFF); break; // ERASE
    }
}

void Mbc7::begin_program(Program operation, std::uint16_t data) noexcept {
    phase_ = Phase::done;
    if (write_enabled_) {
        program_ = operation;
        program_data_ = data;
    }
}

void Mbc7::tick(std::uint32_t cycles, std::span<std::uint8_t> eeprom) noexcept {
    if (busy_cycles_ == 0) return;
    if (cycles < busy_cycles_) {
        busy_cycles_ -= cycles;
        return;
    }
    busy_cycles_ = 0;
    const std::size_t first = program_ == Program::all ? 0U : 2U * address_;
    const auto end = program_ == Program::all ? eeprom.size() : first + 2;
    for (auto offset = first; offset < end; offset += 2) {
        eeprom[offset] = static_cast<std::uint8_t>(program_data_ >> 8U);
        eeprom[offset + 1] = static_cast<std::uint8_t>(program_data_);
    }
    program_ = Program::none;
    data_out_ = true;
}

} // namespace steamgb::detail
