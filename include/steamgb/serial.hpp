#pragma once

#include <cstdint>
#include <vector>

namespace steamgb {

/// Deterministic DMG serial port. The normal internal clock is 8192 Hz
/// (512 CPU T-cycles per bit) and its phase follows DIV; CGB fast serial and
/// network link are not yet supported. External-clock transfers advance only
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
    [[nodiscard]] bool tick(std::uint32_t t_cycles);

    /// Supply one external clock edge and its incoming data bit.
    /// Returns true exactly when this edge completes a transfer.
    [[nodiscard]] bool clock_external(bool incoming_bit = true);

    /// Drain all bytes transmitted by completed transfers.
    [[nodiscard]] std::vector<std::uint8_t> take_output();

private:
    std::uint8_t data_{};
    std::uint8_t control_{0x7E};
    std::uint8_t bits_remaining_{};
    std::uint16_t cycles_to_edge_{};
    std::uint8_t transmitted_byte_{};
    std::vector<std::uint8_t> output_{};

    void shift(bool incoming_bit) noexcept;
    void complete();
};

} // namespace steamgb
