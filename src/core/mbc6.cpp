// SPDX-License-Identifier: Apache-2.0

#include "steamgb/detail/mbc6.hpp"

#include <algorithm>

namespace steamgb::detail {
namespace {

constexpr std::size_t kRomWindowBytes = 0x2000;
constexpr std::size_t kRamWindowBytes = 0x1000;
constexpr std::size_t kSectorBytes = 128 * 1024;
constexpr std::uint32_t kBaseClock = 4'194'304;
// Deterministic busy intervals. Model status polling; these are not
// claims about exact erase/program time or flash endurance.
constexpr std::uint32_t kProgramCycles = kBaseClock / 1000;
constexpr std::uint32_t kEraseCycles = kBaseClock / 2;

} // namespace

void Mbc6::initialize() {
    flash_.resize(kFlashBytes + kHiddenBytes, 0xFF);
}

std::uint8_t Mbc6::read(std::uint16_t address, std::span<const std::uint8_t> rom,
                       std::span<const std::uint8_t> ram) const noexcept {
    if (address < 0x4000U) return address < rom.size() ? rom[address] : 0xFF;
    if (address < 0x8000U) {
        const auto& window = windows_[(address - 0x4000U) / kRomWindowBytes];
        const auto offset = window.bank * kRomWindowBytes + address % kRomWindowBytes;
        if (window.flash) return flash_enabled_ ? read_flash(offset) : 0xFF;
        return rom.empty() ? 0xFF : rom[offset % rom.size()];
    }
    if (address >= 0xA000U && address < 0xC000U && ram_enabled_) {
        const auto bank = ram_bank_[(address - 0xA000U) / kRamWindowBytes];
        return ram[bank * kRamWindowBytes + address % kRamWindowBytes];
    }
    return 0xFF;
}

void Mbc6::write(std::uint16_t address, std::uint8_t value,
                 std::span<std::uint8_t> ram) noexcept {
    if (address < 0x0400U) ram_enabled_ = (value & 0x0FU) == 0x0AU;
    else if (address < 0x0C00U) ram_bank_[(address - 0x0400U) / 0x0400U] = value & 7U;
    else if (address < 0x1000U) flash_enabled_ = (value & 1U) != 0;
    else if (address == 0x1000U) flash_write_enabled_ = (value & 1U) != 0;
    else if (address >= 0x2000U && address < 0x4000U) {
        auto& window = windows_[(address - 0x2000U) / 0x1000U];
        if ((address & 0x0800U) == 0) window.bank = value & 0x7FU;
        else if (value == 0 || value == 8) window.flash = value == 8;
    } else if (address >= 0x4000U && address < 0x8000U && flash_enabled_) {
        const auto& window = windows_[(address - 0x4000U) / kRomWindowBytes];
        if (window.flash) {
            write_flash(window.bank * kRomWindowBytes + address % kRomWindowBytes, value);
        }
    } else if (address >= 0xA000U && address < 0xC000U && ram_enabled_) {
        const auto bank = ram_bank_[(address - 0xA000U) / kRamWindowBytes];
        ram[bank * kRamWindowBytes + address % kRamWindowBytes] = value;
    }
}

bool Mbc6::writable(std::size_t address) const noexcept {
    if (address >= kFlashBytes) return flash_write_enabled_;
    return address >= kSectorBytes || (flash_write_enabled_ && !sector_zero_protected_);
}

std::uint8_t Mbc6::read_flash(std::size_t address) const noexcept {
    if (mode_ == FlashMode::id) {
        if ((address & 0xFFU) == 0) return 0xC2; // Macronix.
        if ((address & 0xFFU) == 1) return 0x81; // MX29F008TC.
        return 0xFF;
    }
    if (mode_ == FlashMode::hidden) return flash_[kFlashBytes + (address & 0xFFU)];
    if (mode_ != FlashMode::array) {
        return static_cast<std::uint8_t>((busy_cycles_ == 0 ? 0x80U : 0U) |
            (failed_ ? 0x10U : 0U) | (sector_zero_protected_ ? 2U : 0U));
    }
    return flash_[address];
}

void Mbc6::write_flash(std::size_t address, std::uint8_t value) noexcept {
    if (busy_cycles_ != 0) return;
    if (mode_ == FlashMode::program || mode_ == FlashMode::program_hidden) {
        const auto offset = mode_ == FlashMode::program_hidden
            ? kFlashBytes + (address & 0xFFU) : address;
        if (program_count_ == 0) program_start_ = offset;
        if (program_count_ < program_.size() && program_start_ % program_.size() == 0 &&
            offset == program_start_ + program_count_) {
            // F0 is a valid data byte while filling the page.
            program_[program_count_++] = value;
            return;
        }
        if (value != 0xF0U) {
            if (program_count_ == program_.size() &&
                offset == program_start_ + program_.size() - 1 && writable(offset)) {
                start(Operation::program, program_start_, program_.size(), kProgramCycles);
            } else {
                failed_ = true;
                mode_ = FlashMode::status;
            }
            return;
        }
    }
    if (value == 0xF0U) {
        mode_ = FlashMode::array;
        unlock_step_ = extended_command_ = 0;
        return;
    }

    const auto command_address = address & 0x7FFFU;
    if (unlock_step_ == 0) {
        if (command_address == 0x5555U && value == 0xAAU) ++unlock_step_;
    } else if (unlock_step_ == 1) {
        unlock_step_ = command_address == 0x2AAAU && value == 0x55U ? 2 : 0;
        if (unlock_step_ == 0) extended_command_ = 0;
    } else {
        unlock_step_ = 0;
        decode_flash_command(address, value);
    }
}

void Mbc6::decode_flash_command(std::size_t address, std::uint8_t value) noexcept {
    const auto extended = extended_command_;
    extended_command_ = 0;
    const bool command_address = (address & 0x7FFFU) == 0x5555U;
    failed_ = false;
    if (extended == 0x80U && value == 0x30U) {
        if (writable(address)) {
            start(Operation::erase, address / kSectorBytes * kSectorBytes, kSectorBytes, kEraseCycles);
        } else {
            failed_ = true;
            mode_ = FlashMode::status;
        }
        return;
    }
    if (!command_address) return;
    switch (extended) {
    case 0x80:
        if (value == 0x10U) {
            const auto first = writable(0) ? 0U : kSectorBytes;
            start(Operation::erase, first, kFlashBytes - first, kEraseCycles);
        }
        return;
    case 0x77:
        if (value == 0x77U) mode_ = FlashMode::hidden;
        return;
    case 0x60:
        if (!flash_write_enabled_) {
            failed_ = true;
            mode_ = FlashMode::status;
        } else if (value == 0x04U) {
            start(Operation::erase, kFlashBytes, kHiddenBytes, kEraseCycles);
        } else if (value == 0x20U || value == 0x40U) {
            start(value == 0x20U ? Operation::protect : Operation::unprotect, 0, 0, kProgramCycles);
        } else if (value == 0xE0U) {
            mode_ = FlashMode::program_hidden;
            program_count_ = 0;
        }
        return;
    default:
        break;
    }
    if (value == 0x90U) mode_ = FlashMode::id;
    else if (value == 0xA0U) {
        mode_ = FlashMode::program;
        program_count_ = 0;
    } else if (value == 0x80U || value == 0x60U || value == 0x77U) {
        extended_command_ = value;
    }
}

void Mbc6::start(Operation operation, std::size_t begin, std::size_t length,
                 std::uint32_t cycles) noexcept {
    operation_ = operation;
    operation_start_ = begin;
    operation_length_ = length;
    busy_cycles_ = cycles;
    mode_ = FlashMode::status;
}

void Mbc6::tick(std::uint32_t cycles) noexcept {
    if (busy_cycles_ == 0) return;
    if (cycles < busy_cycles_) {
        busy_cycles_ -= cycles;
        return;
    }
    busy_cycles_ = 0;
    switch (operation_) {
    case Operation::program:
        for (std::size_t i = 0; i < operation_length_; ++i) {
            flash_[operation_start_ + i] &= program_[i];
        }
        break;
    case Operation::erase:
        std::fill_n(flash_.begin() + operation_start_, operation_length_, 0xFF);
        break;
    case Operation::protect: sector_zero_protected_ = true; break;
    case Operation::unprotect: sector_zero_protected_ = false; break;
    case Operation::none: break;
    }
    operation_ = Operation::none;
}

void Mbc6::append_persistent(std::vector<std::uint8_t>& bytes) const {
    bytes.insert(bytes.end(), flash_.begin(), flash_.end());
    bytes.push_back(sector_zero_protected_ ? 1 : 0);
}

bool Mbc6::restore_persistent(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.size() != kPersistentBytes || bytes.back() > 1) return false;
    std::copy_n(bytes.begin(), flash_.size(), flash_.begin());
    sector_zero_protected_ = bytes.back() != 0;
    return true;
}

} // namespace steamgb::detail
