// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <vector>

namespace steamgb {

/// Deterministic serial port. The internal clock uses 512 CPU T-cycles per
/// bit, or 16 CPU T-cycles in CGB fast mode. The first edge follows DIV.
/// External-clock transfers advance only
/// through clock_external.
class SerialPort final {
public:
    /// Initialize the serial control register to its post-boot model value.
    void reset_post_boot(bool cgb) noexcept;

    /// Read/write SB ($FF01) or SC ($FF02).
    [[nodiscard]] std::uint8_t read(std::uint16_t address) const noexcept;
    void write(
        std::uint16_t address,
        std::uint8_t value,
        std::uint16_t divider_phase = 0
    ) noexcept;

    /// Advance the internal-clock transfer by emulated CPU T-cycles.
    /// Returns true exactly when this call completes a transfer.
    using ExchangeBit = bool (*)(void* peer, bool outgoing);
    [[nodiscard]] bool tick(std::uint32_t t_cycles, ExchangeBit exchange = nullptr, void* peer = nullptr);

    /// Supply one external clock edge and its incoming data bit.
    /// Returns true exactly when this edge completes a transfer.
    [[nodiscard]] bool clock_external(bool incoming_bit = true);
    [[nodiscard]] bool external_output_bit() const noexcept;

    /// Drain all bytes transmitted by completed transfers.
    [[nodiscard]] std::vector<std::uint8_t> take_output();

private:
    std::uint8_t data_{};
    std::uint8_t control_{0x7E};
    std::uint8_t bits_remaining_{};
    std::uint16_t cycles_to_edge_{};
    std::uint8_t transmitted_byte_{};
    bool cgb_{};
    std::vector<std::uint8_t> output_{};

    [[nodiscard]] std::uint16_t cycles_per_bit() const noexcept;
    void shift(bool incoming_bit) noexcept;
    void complete();
};

} // namespace steamgb
