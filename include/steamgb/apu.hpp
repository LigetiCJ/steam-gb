// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace steamgb {

enum class CgbRevision : std::uint8_t;

/// A small, deterministic DMG/CGB audio unit. This is a digital approximation:
/// it does not model analog filtering, DAC quirks, or sub-cycle register timing.
/// PCM is sampled from the current digital channel levels using a rational
/// phase accumulator (no band-limited interpolation), so high frequencies may
/// alias. DIV-APU phase and active wave RAM behavior are modeled at T-cycle
/// granularity; exact CPU/APU sub-cycle collisions are not represented.
class Apu final {
public:
    static constexpr std::uint32_t kClockRate = 4'194'304;
    static constexpr std::uint32_t kDefaultSampleRate = 48'000;

    enum class HardwareMode : std::uint8_t {
        dmg,
        cgb,
    };

    struct StereoSample {
        std::int16_t left{};
        std::int16_t right{};

        friend bool operator==(const StereoSample&, const StereoSample&) = default;
    };

    explicit Apu(
        std::uint32_t sample_rate = kDefaultSampleRate,
        HardwareMode hardware_mode = HardwareMode::dmg
    );

    /// Initialize the documented DMG boot-ROM handoff register/channel state.
    void reset_dmg_post_boot() noexcept;
    /// Initialize the CGB boot-ROM handoff state for its selected revision and
    /// native/DMG-compatibility boot path.
    void reset_cgb_post_boot(CgbRevision revision, bool compatibility_mode) noexcept;

    /// Read/write an APU register in the FF10-FF3F range.
    /// Addresses outside that range read as FF and ignore writes.
    [[nodiscard]] std::uint8_t read(std::uint16_t address) const noexcept;
    void write(std::uint16_t address, std::uint8_t value) noexcept;
    [[nodiscard]] std::uint8_t pcm12() const noexcept;
    [[nodiscard]] std::uint8_t pcm34() const noexcept;

    /// Advance by emulated CPU T-cycles.
    void tick(std::uint32_t t_cycles);

    /// Return and remove all PCM frames accumulated since the previous call.
    [[nodiscard]] std::vector<StereoSample> take_samples();
    [[nodiscard]] std::uint32_t sample_rate() const noexcept { return sample_rate_; }

private:
    struct Pulse {
        bool enabled{};
        bool length_enable{};
        std::uint16_t length{};
        std::uint16_t frequency{};
        std::uint16_t timer{};
        std::uint8_t duty{};
        std::uint8_t phase{};
        std::uint8_t volume{};
        std::uint8_t envelope_timer{};
    };

    struct Wave {
        bool enabled{};
        bool dac_enabled{};
        bool length_enable{};
        bool sample_fetched{};
        std::uint8_t access_ticks{};
        std::uint16_t length{};
        std::uint16_t frequency{};
        std::uint16_t timer{};
        std::uint8_t position{};
        std::uint8_t sample{};
    };

    struct Noise {
        bool enabled{};
        bool length_enable{};
        std::uint16_t length{};
        std::uint32_t timer{};
        std::uint16_t lfsr{0x7FFF};
        std::uint8_t volume{};
        std::uint8_t envelope_timer{};
    };

    std::array<std::uint8_t, 0x20> registers_{};
    std::array<std::uint8_t, 0x10> wave_ram_{};
    Pulse pulse1_{};
    Pulse pulse2_{};
    Wave wave_{};
    Noise noise_{};
    bool powered_{};
    std::uint32_t sample_rate_{};
    HardwareMode hardware_mode_{HardwareMode::dmg};
    std::uint32_t sample_phase_{};
    std::uint32_t sequencer_cycles_{};
    std::uint8_t sequencer_step_{};
    std::uint16_t sweep_shadow_{};
    std::uint8_t sweep_timer_{};
    bool sweep_enabled_{};
    bool sweep_negate_used_{};
    std::vector<StereoSample> samples_{};

    [[nodiscard]] std::uint8_t read_register(std::uint8_t offset) const noexcept;
    void write_register(std::uint8_t offset, std::uint8_t value) noexcept;
    void power_off() noexcept;
    void trigger_pulse(Pulse& pulse, bool with_sweep) noexcept;
    void trigger_wave() noexcept;
    void trigger_noise() noexcept;
    [[nodiscard]] bool next_frame_step_clocks_length() const noexcept;
    void apply_length_enable(bool was_enabled, bool new_enabled,
                             bool& is_enabled, bool& channel_enabled,
                             std::uint16_t& length) noexcept;
    void clock_frame_sequencer() noexcept;
    void clock_length_counters() noexcept;
    void clock_envelopes() noexcept;
    void clock_sweep() noexcept;
    void clock_channels() noexcept;
    void emit_sample();
    [[nodiscard]] std::uint16_t sweep_calculate() noexcept;
    [[nodiscard]] std::uint8_t pulse_output(const Pulse& pulse) const noexcept;
    [[nodiscard]] std::uint8_t wave_output() const noexcept;
    [[nodiscard]] std::uint8_t noise_output() const noexcept;
    [[nodiscard]] std::uint8_t wave_ram_access_index() const noexcept;
};

} // namespace steamgb
