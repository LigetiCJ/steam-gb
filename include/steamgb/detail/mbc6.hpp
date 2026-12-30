// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace steamgb::detail {

class Mbc6 {
public:
    static constexpr std::size_t kRamBytes = 32 * 1024;
    static constexpr std::size_t kFlashBytes = 1024 * 1024;
    static constexpr std::size_t kHiddenBytes = 256;
    static constexpr std::size_t kPersistentBytes = kFlashBytes + kHiddenBytes + 1;

    void initialize();
    [[nodiscard]] std::uint8_t read(std::uint16_t address,
        std::span<const std::uint8_t> rom, std::span<const std::uint8_t> ram) const noexcept;
    void write(std::uint16_t address, std::uint8_t value, std::span<std::uint8_t> ram) noexcept;
    void tick(std::uint32_t cycles) noexcept;
    void append_persistent(std::vector<std::uint8_t>& bytes) const;
    [[nodiscard]] bool restore_persistent(std::span<const std::uint8_t> bytes) noexcept;

private:
    enum class FlashMode { array, id, hidden, program, program_hidden, status };
    enum class Operation { none, program, erase, protect, unprotect };
    struct Window {
        std::uint8_t bank{};
        bool flash{};
    };

    [[nodiscard]] bool writable(std::size_t address) const noexcept;
    [[nodiscard]] std::uint8_t read_flash(std::size_t address) const noexcept;
    void write_flash(std::size_t address, std::uint8_t value) noexcept;
    void decode_flash_command(std::size_t address, std::uint8_t value) noexcept;
    void start(Operation operation, std::size_t begin, std::size_t length,
                std::uint32_t cycles) noexcept;

    std::vector<std::uint8_t> flash_;
    std::array<Window, 2> windows_{{{2, false}, {3, false}}};
    std::array<std::uint8_t, 2> ram_bank_{};
    bool ram_enabled_{};
    bool flash_enabled_{};
    bool flash_write_enabled_{};
    bool sector_zero_protected_{};
    bool failed_{};
    FlashMode mode_{FlashMode::array};
    Operation operation_{Operation::none};
    std::uint8_t unlock_step_{};
    std::uint8_t extended_command_{};
    std::uint32_t busy_cycles_{};
    std::size_t operation_start_{};
    std::size_t operation_length_{};
    std::size_t program_start_{};
    std::size_t program_count_{};
    std::array<std::uint8_t, 128> program_{};
};

} // namespace steamgb::detail
