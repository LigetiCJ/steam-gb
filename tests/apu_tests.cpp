#include "steamgb/apu.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void power_on(steamgb::Apu& apu) {
    apu.write(0xFF26, 0x80);
}

void setup_pulse(steamgb::Apu& apu) {
    power_on(apu);
    apu.write(0xFF24, 0x77);
    apu.write(0xFF25, 0x11);
    apu.write(0xFF11, 0x80);
    apu.write(0xFF12, 0xF0);
    apu.write(0xFF13, 0xF0);
    apu.write(0xFF14, 0x87);
}

void test_registers_and_wave_ram() {
    steamgb::Apu apu;
    check(apu.read(0xFF26) == 0x70, "NR52 reports powered-off state and fixed bits");
    apu.write(0xFF24, 0x56);
    check(apu.read(0xFF24) == 0x00, "ordinary registers read back cleared while off");

    apu.write(0xFF30, 0xA5);
    check(apu.read(0xFF30) == 0xA5, "wave RAM remains accessible while powered off");
    power_on(apu);
    check(apu.read(0xFF26) == 0xF0, "NR52 reports master power after enable");
    check(apu.read(0xFF24) == 0x00, "powered-off register writes were ignored");

    apu.write(0xFF11, 0xC5);
    check(apu.read(0xFF11) == 0xFF, "length/duty register has fixed read bits");
    check(apu.read(0xFF13) == 0xFF, "frequency low register is write-only");
    apu.write(0xFF25, 0xA5);
    check(apu.read(0xFF25) == 0xA5, "channel routing register reads back");
    check(apu.read(0xFEFF) == 0xFF, "out-of-range reads return FF");

    apu.write(0xFF10, 0x00);
    check(apu.read(0xFF10) == 0x80, "sweep register fixed high bit reads as one");
}

void test_trigger_length_and_envelope_status() {
    steamgb::Apu apu;
    power_on(apu);
    apu.write(0xFF11, 0x3F); // one length tick
    apu.write(0xFF12, 0x11); // nonzero DAC, volume 1, falling envelope
    apu.write(0xFF14, 0x80); // trigger, length disabled
    check((apu.read(0xFF26) & 1U) != 0, "pulse channel turns on when triggered");
    apu.tick(65'536);
    check((apu.read(0xFF26) & 1U) != 0,
          "envelope reaching zero does not turn off the channel");

    steamgb::Apu length_limited;
    power_on(length_limited);
    length_limited.write(0xFF11, 0x3F);
    length_limited.write(0xFF12, 0xF0);
    length_limited.write(0xFF14, 0xC0);
    length_limited.tick(16'384);
    check((length_limited.read(0xFF26) & 1U) == 0,
          "enabled one-step length counter disables the pulse channel");
}

void test_pulse_sweep() {
    steamgb::Apu apu;
    power_on(apu);
    apu.write(0xFF10, 0x11); // pace 1, add half the shadow frequency
    apu.write(0xFF12, 0xF0);
    apu.write(0xFF13, 0x20); // initial period 800
    apu.write(0xFF14, 0x83);
    apu.tick(24'576); // three frame-sequencer ticks, including sweep step 2
    check((apu.read(0xFF26) & 1U) != 0, "non-overflowing sweep keeps channel active");
    apu.tick(24'576);
    check((apu.read(0xFF26) & 1U) == 0,
          "later sweep overflow disables channel 1");
}

void test_deterministic_samples_and_power_off() {
    steamgb::Apu first;
    steamgb::Apu second;
    setup_pulse(first);
    setup_pulse(second);
    first.tick(200'000);
    second.tick(200'000);
    const auto first_samples = first.take_samples();
    const auto second_samples = second.take_samples();
    const auto expected_frames = static_cast<std::uint64_t>(48'000U) * 200'000U /
                                 steamgb::Apu::kClockRate;
    check(first_samples.size() == expected_frames,
          "rational sample clock produces the expected frame count");
    check(first_samples == second_samples, "identical APU inputs produce identical PCM");
    check(std::any_of(first_samples.begin(), first_samples.end(), [](const auto& sample) {
              return sample.left != 0 || sample.right != 0;
          }),
          "triggered and routed pulse produces non-silent PCM");
    check(first.take_samples().empty(), "taking samples drains the output queue");

    first.write(0xFF30, 0x3C);
    first.write(0xFF26, 0x00);
    first.write(0xFF12, 0xF0);
    first.tick(100'000);
    const auto silence = first.take_samples();
    check(std::all_of(silence.begin(), silence.end(), [](const auto& sample) {
              return sample.left == 0 && sample.right == 0;
          }),
          "powered-off APU emits silence");
    check(first.read(0xFF26) == 0x70, "master-off clears channel status");
    check(first.read(0xFF30) == 0x3C, "power-off preserves wave RAM");
}

} // namespace

int main() {
    test_registers_and_wave_ram();
    test_trigger_length_and_envelope_status();
    test_pulse_sweep();
    test_deterministic_samples_and_power_off();
    return failures == 0 ? 0 : 1;
}
