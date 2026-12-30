// SPDX-License-Identifier: Apache-2.0

#include "steamgb/apu.hpp"
#include "steamgb/memory_bus.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace steamgb {
namespace {

constexpr std::array<std::uint8_t, 4> kPulseDuty{0x01, 0x03, 0x0F, 0xFC};
constexpr std::array<std::uint8_t, 8> kNoiseDivisors{8, 16, 32, 48, 64, 80, 96, 112};

std::uint16_t pulse_period(std::uint16_t frequency) noexcept {
    return static_cast<std::uint16_t>((2048U - frequency) * 4U);
}

std::uint16_t wave_period(std::uint16_t frequency) noexcept {
    return static_cast<std::uint16_t>((2048U - frequency) * 2U);
}

} // namespace

Apu::Apu(std::uint32_t sample_rate, HardwareMode hardware_mode)
    : sample_rate_(sample_rate), hardware_mode_(hardware_mode) {
    if (sample_rate_ == 0 || sample_rate_ > kClockRate) {
        throw std::invalid_argument("APU sample rate must be between 1 and the DMG clock rate");
    }
}

void Apu::reset_dmg_post_boot() noexcept {
    registers_.fill(0);
    // Stored bits are the writable channel state; read-only/fixed bits are
    // supplied by read_register(), producing the documented handoff values.
    registers_[0x01] = 0x80; // NR11 duty 2; length bits read back as ones.
    registers_[0x02] = 0xF3;
    registers_[0x06] = 0x00;
    registers_[0x07] = 0x00;
    registers_[0x0A] = 0x00;
    registers_[0x0C] = 0x00;
    registers_[0x11] = 0x00;
    registers_[0x12] = 0x00;
    registers_[0x14] = 0x77;
    registers_[0x15] = 0xF3;

    powered_ = true;
    pulse1_ = {};
    pulse1_.enabled = true;
    pulse1_.duty = 2;
    pulse1_.frequency = 0x07FF;
    pulse1_.timer = pulse_period(pulse1_.frequency);
    pulse1_.length = 64;
    pulse1_.volume = 15;
    pulse1_.envelope_timer = 3;
    pulse2_ = {};
    wave_ = {};
    noise_ = {};
    sweep_shadow_ = pulse1_.frequency;
    sweep_timer_ = 0;
    sweep_enabled_ = false;
    sweep_negate_used_ = false;
    sequencer_cycles_ = 0;
    sequencer_step_ = 0;
}

void Apu::reset_cgb_post_boot(
    CgbRevision revision,
    bool compatibility_mode
) noexcept {
    reset_dmg_post_boot();
    hardware_mode_ = HardwareMode::cgb;
    pulse1_.enabled = compatibility_mode;
    // The compatibility handoff retains NR52's channel flag, with silent
    // channel output (also observable via PCM12 in Non-CGB Mode).
    pulse1_.volume = 0;

    // CGB0's boot ROM leaves wave RAM untouched. Later CGB boot ROMs initialize
    // it to an alternating 00/FF pattern during their sound setup.
    if (revision != CgbRevision::cgb0) {
        for (std::size_t index = 0; index < wave_ram_.size(); ++index) {
            wave_ram_[index] = (index & 1U) == 0 ? 0x00 : 0xFF;
        }
    }
}

std::uint8_t Apu::read(std::uint16_t address) const noexcept {
    if (address < 0xFF10 || address > 0xFF3F) {
        return 0xFF;
    }
    const auto offset = static_cast<std::uint8_t>(address - 0xFF10);
    if (offset >= 0x20) {
        if (wave_.enabled) {
            if (hardware_mode_ == HardwareMode::dmg && !wave_.access_ticks) return 0xFF;
            return wave_ram_[wave_ram_access_index()];
        }
        return wave_ram_[offset - 0x20];
    }
    if (offset == 0x16) {
        return static_cast<std::uint8_t>(
            0x70U | (powered_ ? 0x80U : 0U) |
            (noise_.enabled ? 0x08U : 0U) |
            (wave_.enabled ? 0x04U : 0U) |
            (pulse2_.enabled ? 0x02U : 0U) |
            (pulse1_.enabled ? 0x01U : 0U)
        );
    }
    return read_register(offset);
}

void Apu::write(std::uint16_t address, std::uint8_t value) noexcept {
    if (address < 0xFF10 || address > 0xFF3F) {
        return;
    }
    const auto offset = static_cast<std::uint8_t>(address - 0xFF10);
    if (offset >= 0x20) {
        if (wave_.enabled) {
            if (hardware_mode_ == HardwareMode::cgb || wave_.access_ticks) {
                wave_ram_[wave_ram_access_index()] = value;
            }
        } else {
            wave_ram_[offset - 0x20] = value;
        }
        return;
    }
    if (offset == 0x16) {
        const bool turn_on = (value & 0x80U) != 0;
        if (!turn_on) {
            if (powered_) {
                power_off();
            }
        } else if (!powered_) {
            powered_ = true;
            registers_.fill(0);
            if (hardware_mode_ == HardwareMode::cgb) {
                pulse1_.length = 0;
                pulse2_.length = 0;
                wave_.length = 0;
                noise_.length = 0;
            }
            // Start with step 0 as the next DIV-APU event.
            sequencer_step_ = 7;
        }
        return;
    }
    if (powered_) {
        write_register(offset, value);
    } else {
        // On DMG, the four length counters remain writable while the APU is
        // off. CGB hardware ignores these writes.
        if (hardware_mode_ == HardwareMode::dmg) {
            switch (offset) {
            case 0x01:
                pulse1_.length = static_cast<std::uint16_t>(
                    64U - (value & 0x3FU)
                );
                break;
            case 0x06:
                pulse2_.length = static_cast<std::uint16_t>(
                    64U - (value & 0x3FU)
                );
                break;
            case 0x0B:
                wave_.length = static_cast<std::uint16_t>(256U - value);
                break;
            case 0x10:
                noise_.length = static_cast<std::uint16_t>(
                    64U - (value & 0x3FU)
                );
                break;
            default:
                break;
            }
        }
    }
}

void Apu::tick(std::uint32_t t_cycles) {
    for (std::uint32_t cycle = 0; cycle < t_cycles; ++cycle) {
        if (powered_) {
            clock_channels();
        }

        ++sequencer_cycles_;
        if (sequencer_cycles_ == 8192) {
            sequencer_cycles_ = 0;
            if (powered_) {
                sequencer_step_ = static_cast<std::uint8_t>(
                    (sequencer_step_ + 1U) & 7U
                );
                clock_frame_sequencer();
            }
        }

        sample_phase_ += sample_rate_;
        if (sample_phase_ >= kClockRate) {
            sample_phase_ -= kClockRate;
            emit_sample();
        }
    }
}

std::vector<Apu::StereoSample> Apu::take_samples() {
    std::vector<StereoSample> result;
    result.swap(samples_);
    return result;
}

std::uint8_t Apu::read_register(std::uint8_t offset) const noexcept {
    switch (offset) {
    case 0x00: return static_cast<std::uint8_t>(registers_[offset] | 0x80U);
    case 0x01: return static_cast<std::uint8_t>(registers_[offset] | 0x3FU);
    case 0x03: return 0xFF;
    case 0x04: return static_cast<std::uint8_t>(registers_[offset] | 0xBFU);
    case 0x05: return 0xFF;
    case 0x06: return static_cast<std::uint8_t>(registers_[offset] | 0x3FU);
    case 0x08: return 0xFF;
    case 0x09: return static_cast<std::uint8_t>(registers_[offset] | 0xBFU);
    case 0x0A: return static_cast<std::uint8_t>(registers_[offset] | 0x7FU);
    case 0x0B: return 0xFF;
    case 0x0C: return static_cast<std::uint8_t>(registers_[offset] | 0x9FU);
    case 0x0D: return 0xFF;
    case 0x0E: return static_cast<std::uint8_t>(registers_[offset] | 0xBFU);
    case 0x10: return 0xFF;
    case 0x13: return static_cast<std::uint8_t>(registers_[offset] | 0xBFU);
    case 0x16: return static_cast<std::uint8_t>(registers_[offset] | 0x70U);
    default:
        if (offset > 0x16) {
            return 0xFF;
        }
        return registers_[offset];
    }
}

void Apu::write_register(std::uint8_t offset, std::uint8_t value) noexcept {
    if (offset == 0x05 || offset == 0x0F || offset > 0x16) {
        return;
    }

    if (offset == 0x00 && sweep_negate_used_ &&
        (registers_[0x00] & 0x08U) != 0 && (value & 0x08U) == 0) {
        pulse1_.enabled = false;
    }
    registers_[offset] = value;

    switch (offset) {
    case 0x01:
        pulse1_.duty = static_cast<std::uint8_t>(value >> 6U);
        pulse1_.length = static_cast<std::uint16_t>(64U - (value & 0x3FU));
        break;
    case 0x02:
        if ((value & 0xF8U) == 0) pulse1_.enabled = false;
        break;
    case 0x03:
        pulse1_.frequency = static_cast<std::uint16_t>(
            (pulse1_.frequency & 0x0700U) | value
        );
        break;
    case 0x04:
        pulse1_.frequency = static_cast<std::uint16_t>(
            (pulse1_.frequency & 0x00FFU) | ((value & 0x07U) << 8U)
        );
        apply_length_enable(pulse1_.length_enable, (value & 0x40U) != 0,
                            pulse1_.length_enable, pulse1_.enabled,
                            pulse1_.length);
        if ((value & 0x80U) != 0) trigger_pulse(pulse1_, true);
        break;
    case 0x06:
        pulse2_.duty = static_cast<std::uint8_t>(value >> 6U);
        pulse2_.length = static_cast<std::uint16_t>(64U - (value & 0x3FU));
        break;
    case 0x07:
        if ((value & 0xF8U) == 0) pulse2_.enabled = false;
        break;
    case 0x08:
        pulse2_.frequency = static_cast<std::uint16_t>(
            (pulse2_.frequency & 0x0700U) | value
        );
        break;
    case 0x09:
        pulse2_.frequency = static_cast<std::uint16_t>(
            (pulse2_.frequency & 0x00FFU) | ((value & 0x07U) << 8U)
        );
        apply_length_enable(pulse2_.length_enable, (value & 0x40U) != 0,
                            pulse2_.length_enable, pulse2_.enabled,
                            pulse2_.length);
        if ((value & 0x80U) != 0) trigger_pulse(pulse2_, false);
        break;
    case 0x0A:
        wave_.dac_enabled = (value & 0x80U) != 0;
        if (!wave_.dac_enabled) wave_.enabled = false;
        break;
    case 0x0B:
        wave_.length = static_cast<std::uint16_t>(256U - value);
        break;
    case 0x0D:
        wave_.frequency = static_cast<std::uint16_t>(
            (wave_.frequency & 0x0700U) | value
        );
        break;
    case 0x0E:
        wave_.frequency = static_cast<std::uint16_t>(
            (wave_.frequency & 0x00FFU) | ((value & 0x07U) << 8U)
        );
        apply_length_enable(wave_.length_enable, (value & 0x40U) != 0,
                            wave_.length_enable, wave_.enabled, wave_.length);
        if ((value & 0x80U) != 0) trigger_wave();
        break;
    case 0x10:
        noise_.length = static_cast<std::uint16_t>(64U - (value & 0x3FU));
        break;
    case 0x11:
        if ((value & 0xF8U) == 0) noise_.enabled = false;
        break;
    case 0x12:
        break;
    case 0x13:
        apply_length_enable(noise_.length_enable, (value & 0x40U) != 0,
                            noise_.length_enable, noise_.enabled,
                            noise_.length);
        if ((value & 0x80U) != 0) trigger_noise();
        break;
    default:
        break;
    }
}

void Apu::power_off() noexcept {
    const auto pulse1_length = pulse1_.length;
    const auto pulse2_length = pulse2_.length;
    const auto wave_length = wave_.length;
    const auto noise_length = noise_.length;
    powered_ = false;
    registers_.fill(0);
    pulse1_ = {};
    pulse2_ = {};
    wave_ = {};
    noise_ = {};
    if (hardware_mode_ == HardwareMode::dmg) {
        pulse1_.length = pulse1_length;
        pulse2_.length = pulse2_length;
        wave_.length = wave_length;
        noise_.length = noise_length;
    }
    sweep_shadow_ = 0;
    sweep_timer_ = 0;
    sweep_enabled_ = false;
    sweep_negate_used_ = false;
}

void Apu::trigger_pulse(Pulse& pulse, bool with_sweep) noexcept {
    if (pulse.length == 0) {
        pulse.length = 64;
        if (pulse.length_enable && !next_frame_step_clocks_length()) {
            --pulse.length;
        }
    }
    pulse.enabled = true;
    pulse.timer = pulse_period(pulse.frequency);
    pulse.phase = 0;
    const std::uint8_t envelope = registers_[&pulse == &pulse1_ ? 0x02 : 0x07];
    pulse.volume = static_cast<std::uint8_t>(envelope >> 4U);
    pulse.envelope_timer = static_cast<std::uint8_t>(envelope & 0x07U);
    if (pulse.envelope_timer == 0) pulse.envelope_timer = 8;
    if ((envelope & 0xF8U) == 0) pulse.enabled = false;

    if (with_sweep) {
        const std::uint8_t sweep = registers_[0x00];
        sweep_shadow_ = pulse1_.frequency;
        sweep_timer_ = static_cast<std::uint8_t>((sweep >> 4U) & 0x07U);
        if (sweep_timer_ == 0) sweep_timer_ = 8;
        sweep_enabled_ = ((sweep >> 4U) & 0x07U) != 0 || (sweep & 0x07U) != 0;
        sweep_negate_used_ = false;
        if ((sweep & 0x07U) != 0) {
            const auto next = sweep_calculate();
            if (next > 2047) pulse1_.enabled = false;
        }
    }
}

void Apu::trigger_wave() noexcept {
    if (wave_.length == 0) {
        wave_.length = 256;
        if (wave_.length_enable && !next_frame_step_clocks_length()) {
            --wave_.length;
        }
    }
    // DMG retrigger corruption uses the upcoming fetch, two ticks before
    // that byte becomes accessible to the CPU.
    if (hardware_mode_ == HardwareMode::dmg &&
        wave_.enabled && wave_.timer == 2) {
        const auto next_position =
            static_cast<std::uint8_t>((wave_.position + 1U) & 31U);
        const auto byte_index = static_cast<std::uint8_t>(next_position / 2U);
        if (byte_index < 4) {
            wave_ram_[0] = wave_ram_[byte_index];
        } else {
            const auto aligned_index = static_cast<std::uint8_t>(byte_index & 0x0CU);
            const std::array<std::uint8_t, 4> corruption{
                wave_ram_[aligned_index],
                wave_ram_[aligned_index + 1U],
                wave_ram_[aligned_index + 2U],
                wave_ram_[aligned_index + 3U]
            };
            std::copy(corruption.begin(), corruption.end(), wave_ram_.begin());
        }
    }
    wave_.enabled = wave_.dac_enabled;
    wave_.timer = wave_period(wave_.frequency);
    // The DMG startup delay applies only to the first sample after trigger.
    if (hardware_mode_ == HardwareMode::dmg) wave_.timer += 6;
    wave_.access_ticks = 0;
    wave_.position = 0;
    wave_.sample_fetched = false;
}

void Apu::trigger_noise() noexcept {
    if (noise_.length == 0) {
        noise_.length = 64;
        if (noise_.length_enable && !next_frame_step_clocks_length()) {
            --noise_.length;
        }
    }
    noise_.enabled = true;
    noise_.lfsr = 0x7FFF;
    noise_.timer = 0;
    const std::uint8_t envelope = registers_[0x11];
    noise_.volume = static_cast<std::uint8_t>(envelope >> 4U);
    noise_.envelope_timer = static_cast<std::uint8_t>(envelope & 0x07U);
    if (noise_.envelope_timer == 0) noise_.envelope_timer = 8;
    if ((envelope & 0xF8U) == 0) noise_.enabled = false;
}

bool Apu::next_frame_step_clocks_length() const noexcept {
    return ((sequencer_step_ + 1U) & 1U) == 0;
}

void Apu::apply_length_enable(
    bool was_enabled,
    bool new_enabled,
    bool& is_enabled,
    bool& channel_enabled,
    std::uint16_t& length
) noexcept {
    is_enabled = new_enabled;
    if (was_enabled || !new_enabled || next_frame_step_clocks_length() ||
        length == 0) {
        return;
    }
    --length;
    if (length == 0) channel_enabled = false;
}

void Apu::clock_frame_sequencer() noexcept {
    if ((sequencer_step_ & 1U) == 0) clock_length_counters();
    if (sequencer_step_ == 2 || sequencer_step_ == 6) clock_sweep();
    if (sequencer_step_ == 7) clock_envelopes();
}

void Apu::clock_length_counters() noexcept {
    const auto clock = [](bool& enabled, bool length_enable, std::uint16_t& length) {
        if (length_enable && length > 0 && --length == 0) enabled = false;
    };
    clock(pulse1_.enabled, pulse1_.length_enable, pulse1_.length);
    clock(pulse2_.enabled, pulse2_.length_enable, pulse2_.length);
    clock(wave_.enabled, wave_.length_enable, wave_.length);
    clock(noise_.enabled, noise_.length_enable, noise_.length);
}

void Apu::clock_envelopes() noexcept {
    const auto clock = [](std::uint8_t reg, std::uint8_t& volume, std::uint8_t& timer) {
        const auto pace = static_cast<std::uint8_t>(reg & 0x07U);
        if (pace == 0) return;
        if (timer > 0) --timer;
        if (timer != 0) return;
        timer = pace;
        if ((reg & 0x08U) != 0) {
            if (volume < 15) ++volume;
        } else if (volume > 0) {
            --volume;
        }
    };
    clock(registers_[0x02], pulse1_.volume, pulse1_.envelope_timer);
    clock(registers_[0x07], pulse2_.volume, pulse2_.envelope_timer);
    clock(registers_[0x11], noise_.volume, noise_.envelope_timer);
}

void Apu::clock_sweep() noexcept {
    if (sweep_timer_ > 0) --sweep_timer_;
    if (sweep_timer_ != 0) return;
    const auto pace = static_cast<std::uint8_t>((registers_[0x00] >> 4U) & 0x07U);
    sweep_timer_ = pace == 0 ? 8 : pace;
    if (!sweep_enabled_ || pace == 0) return;

    const auto next = sweep_calculate();
    if (next > 2047) {
        pulse1_.enabled = false;
        return;
    }
    if ((registers_[0x00] & 0x07U) != 0) {
        sweep_shadow_ = next;
        pulse1_.frequency = next;
        registers_[0x03] = static_cast<std::uint8_t>(next & 0xFFU);
        registers_[0x04] = static_cast<std::uint8_t>(
            (registers_[0x04] & 0xF8U) | ((next >> 8U) & 0x07U)
        );
        if (sweep_calculate() > 2047) pulse1_.enabled = false;
    }
}

void Apu::clock_channels() noexcept {
    if (pulse1_.enabled) {
        if (pulse1_.timer > 0) --pulse1_.timer;
        if (pulse1_.timer == 0) {
            pulse1_.timer = pulse_period(pulse1_.frequency);
            pulse1_.phase = static_cast<std::uint8_t>((pulse1_.phase + 1U) & 7U);
        }
    }
    if (pulse2_.enabled) {
        if (pulse2_.timer > 0) --pulse2_.timer;
        if (pulse2_.timer == 0) {
            pulse2_.timer = pulse_period(pulse2_.frequency);
            pulse2_.phase = static_cast<std::uint8_t>((pulse2_.phase + 1U) & 7U);
        }
    }
    if (wave_.enabled) {
        if (wave_.access_ticks) --wave_.access_ticks;
        if (wave_.timer > 0) --wave_.timer;
        if (wave_.timer == 0) {
            wave_.timer = wave_period(wave_.frequency);
            wave_.position = static_cast<std::uint8_t>((wave_.position + 1U) & 31U);
            wave_.sample_fetched = true;
            wave_.access_ticks = 2;
            const auto byte = wave_ram_[wave_.position / 2U];
            wave_.sample = (wave_.position & 1U) == 0
                ? static_cast<std::uint8_t>(byte >> 4U)
                : static_cast<std::uint8_t>(byte & 0x0FU);
        }
    }
    if (noise_.enabled) {
        if (noise_.timer > 0) --noise_.timer;
        if (noise_.timer == 0) {
            const auto poly = registers_[0x12];
            const auto shift = static_cast<std::uint8_t>(poly >> 4U);
            if (shift < 14) {
                const auto divisor = kNoiseDivisors[poly & 0x07U];
                noise_.timer = static_cast<std::uint32_t>(divisor) << shift;
                const auto bit = static_cast<std::uint16_t>(
                    (noise_.lfsr ^ (noise_.lfsr >> 1U)) & 1U
                );
                noise_.lfsr = static_cast<std::uint16_t>(
                    (noise_.lfsr >> 1U) | (bit << 14U)
                );
                if ((poly & 0x08U) != 0) {
                    noise_.lfsr = static_cast<std::uint16_t>(
                        (noise_.lfsr & static_cast<std::uint16_t>(~(1U << 6U))) |
                        static_cast<std::uint16_t>(bit << 6U)
                    );
                }
            } else {
                noise_.timer = 0xFFFF;
            }
        }
    }
}

std::uint8_t Apu::pcm12() const noexcept {
    return static_cast<std::uint8_t>(pulse_output(pulse1_) | (pulse_output(pulse2_) << 4U));
}

std::uint8_t Apu::pcm34() const noexcept {
    return static_cast<std::uint8_t>(wave_output() | (noise_output() << 4U));
}

void Apu::emit_sample() {
    std::int32_t left = 0;
    std::int32_t right = 0;
    if (powered_) {
        const std::array<std::uint8_t, 4> output{
            pulse_output(pulse1_), pulse_output(pulse2_), wave_output(), noise_output()
        };
        const std::array<bool, 4> active{
            pulse1_.enabled,
            pulse2_.enabled,
            wave_.enabled && ((registers_[0x0C] >> 5U) & 0x03U) != 0,
            noise_.enabled
        };
        const std::uint8_t routing = registers_[0x15];
        for (std::uint8_t channel = 0; channel < 4; ++channel) {
            if (!active[channel]) continue;
            const auto code = output[channel];
            // Center each digital DAC code around zero before routing/mixing.
            const auto centered = static_cast<std::int32_t>(code * 2) - 15;
            if ((routing & (1U << channel)) != 0) right += centered;
            if ((routing & (1U << (channel + 4U))) != 0) left += centered;
        }
        const auto volume = registers_[0x14];
        const auto left_gain = static_cast<std::int32_t>(((volume >> 4U) & 0x07U) + 1U);
        const auto right_gain = static_cast<std::int32_t>((volume & 0x07U) + 1U);
        left = left * left_gain * 512 / 8;
        right = right * right_gain * 512 / 8;
    }
    left = std::clamp(left, -32768, 32767);
    right = std::clamp(right, -32768, 32767);
    samples_.push_back(StereoSample{
        static_cast<std::int16_t>(left), static_cast<std::int16_t>(right)
    });
}

std::uint16_t Apu::sweep_calculate() noexcept {
    const auto sweep = registers_[0x00];
    const auto shift = static_cast<std::uint8_t>(sweep & 0x07U);
    const auto delta = static_cast<std::uint16_t>(sweep_shadow_ >> shift);
    if ((sweep & 0x08U) != 0) {
        sweep_negate_used_ = true;
        return static_cast<std::uint16_t>(sweep_shadow_ - delta);
    }
    return static_cast<std::uint16_t>(sweep_shadow_ + delta);
}

std::uint8_t Apu::pulse_output(const Pulse& pulse) const noexcept {
    if (!pulse.enabled) return 0;
    return (kPulseDuty[pulse.duty] & (1U << pulse.phase)) != 0 ? pulse.volume : 0;
}

std::uint8_t Apu::wave_output() const noexcept {
    if (!wave_.enabled) return 0;
    const auto level = static_cast<std::uint8_t>((registers_[0x0C] >> 5U) & 0x03U);
    if (level == 0) return 0;
    return static_cast<std::uint8_t>(wave_.sample >> (level - 1U));
}

std::uint8_t Apu::noise_output() const noexcept {
    if (!noise_.enabled || (noise_.lfsr & 1U) != 0) return 0;
    return noise_.volume;
}

std::uint8_t Apu::wave_ram_access_index() const noexcept {
    if (hardware_mode_ == HardwareMode::dmg) return wave_.position / 2U;
    if (!wave_.sample_fetched) return 0;

    auto position = static_cast<unsigned>(wave_.position);
    if (wave_period(wave_.frequency) == 4) {
        // When the wave period is one CPU machine cycle, the CGB's wave-RAM
        // fetch address trails the output nibble counter by one fetch phase.
        // Reads at the timer reload boundary observe the previously fetched
        // pair.
        const auto samples_back = wave_.timer == wave_period(wave_.frequency)
            ? 2U : 1U;
        position = (position + 32U - samples_back) & 31U;
    }
    return static_cast<std::uint8_t>(position / 2U);
}

} // namespace steamgb
