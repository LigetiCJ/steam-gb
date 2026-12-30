// SPDX-License-Identifier: Apache-2.0

#include "steamgb/apu.hpp"
#include "steamgb/memory_bus.hpp"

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
    length_limited.tick(16'384);
    length_limited.write(0xFF11, 0x3F);
    length_limited.write(0xFF12, 0xF0);
    length_limited.write(0xFF14, 0xC0);
    length_limited.tick(8'192);
    check((length_limited.read(0xFF26) & 1U) == 0,
          "enabled one-step length counter disables the pulse channel");
}

void test_length_enable_extra_clock() {
    steamgb::Apu first_half;
    power_on(first_half);
    first_half.tick(8'192); // next step does not clock length
    first_half.write(0xFF11, 0x3E); // length = 2
    first_half.write(0xFF12, 0xF0);
    first_half.write(0xFF14, 0x80); // trigger with length disabled
    first_half.write(0xFF14, 0x40); // enable during a non-length step
    first_half.tick(16'384);
    check((first_half.read(0xFF26) & 1U) == 0,
          "enabling length in a non-length half-period immediately decrements");

    steamgb::Apu second_half;
    power_on(second_half);
    second_half.tick(16'384); // next sequencer step clocks length
    second_half.write(0xFF11, 0x3E); // length = 2
    second_half.write(0xFF12, 0xF0);
    second_half.write(0xFF14, 0x80);
    second_half.write(0xFF14, 0x40);
    second_half.tick(8'192);
    check((second_half.read(0xFF26) & 1U) != 0,
          "enabling length before a length step does not add a decrement");
    second_half.tick(8'192);
    check((second_half.read(0xFF26) & 1U) != 0,
          "length remains active across the intervening non-length step");
    second_half.tick(8'192);
    check((second_half.read(0xFF26) & 1U) == 0,
          "the following length step decrements the counter normally");
}

void test_frame_sequencer_phase_after_power_on() {
    steamgb::Apu apu;
    power_on(apu);
    apu.tick(8'192);
    apu.write(0xFF26, 0x00);
    apu.tick(8'192); // the DIV-APU phase keeps advancing while powered off
    power_on(apu);

    apu.write(0xFF10, 0x11); // pace 1, shift 1
    apu.write(0xFF12, 0x08);
    apu.write(0xFF13, 0xE8); // frequency 1000
    apu.write(0xFF14, 0x83);
    apu.tick(8'192);
    check((apu.read(0xFF26) & 1U) != 0,
          "the first post-power-on sequencer step does not sweep");
    apu.tick(8'192);
    check((apu.read(0xFF26) & 1U) != 0,
          "the second post-power-on sequencer step does not sweep");
    apu.tick(8'192);
    check((apu.read(0xFF26) & 1U) == 0,
          "power-on begins with frame-sequencer step zero");
}

void test_length_state_while_powered_off() {
    steamgb::Apu apu;
    power_on(apu);
    apu.write(0xFF20, 0x3E); // noise length = 2
    apu.write(0xFF26, 0x00);
    apu.write(0xFF20, 0x3F); // NR41 is writable while off; length = 1
    apu.tick(16'384);
    power_on(apu);
    apu.write(0xFF21, 0x08); // DAC enabled, silent
    apu.write(0xFF23, 0x80); // trigger, length disabled
    apu.write(0xFF23, 0x40); // extra clock expires the preserved NR41 length
    apu.tick(8'192);
    check((apu.read(0xFF26) & 0x08U) == 0,
          "NR41 writes and length state survive power-off without off-state clocks");

    steamgb::Apu pulse;
    power_on(pulse);
    pulse.write(0xFF11, 0x3E); // length = 2
    pulse.write(0xFF12, 0x08);
    pulse.write(0xFF14, 0x80);
    pulse.write(0xFF26, 0x00);
    pulse.tick(16'384);
    power_on(pulse);
    pulse.write(0xFF12, 0x08);
    pulse.write(0xFF14, 0x80);
    pulse.write(0xFF14, 0x40);
    pulse.tick(16'384);
    check((pulse.read(0xFF26) & 1U) != 0,
          "pulse length survives power-off and has not yet expired");
    pulse.tick(8'192);
    check((pulse.read(0xFF26) & 1U) == 0,
          "preserved pulse length expires after its remaining length clocks");
}

void test_power_off_preserves_pulse2_and_wave_lengths() {
    const auto check_preserved_length = [](
        std::uint16_t length_register,
        std::uint8_t length_value,
        std::uint16_t dac_register,
        std::uint8_t dac_value,
        std::uint16_t control_register,
        std::uint8_t status_mask,
        std::uint16_t length
    ) {
        steamgb::Apu apu;
        power_on(apu);
        apu.write(length_register, length_value);
        apu.write(dac_register, dac_value);
        apu.write(control_register, 0xC0);
        apu.write(0xFF26, 0x00);
        apu.tick(1'048'576); // DIV-APU phase advances; lengths do not clock.
        power_on(apu);
        apu.write(dac_register, dac_value);
        apu.write(control_register, 0xC0);

        apu.tick(static_cast<std::uint32_t>(length - 1U) * 16'384U);
        check((apu.read(0xFF26) & status_mask) != 0,
              "pulse 2/wave preserved length remains active through its last count");
        apu.tick(16'384);
        check((apu.read(0xFF26) & status_mask) == 0,
              "pulse 2/wave preserved length expires on its final count");
    };

    check_preserved_length(0xFF16, 0x1E, 0xFF17, 0x08, 0xFF19, 0x02, 34);
    check_preserved_length(0xFF1B, 0xBC, 0xFF1A, 0x80, 0xFF1E, 0x04, 68);
}

void test_length_register_writes_while_powered_off() {
    const auto check_off_write = [](
        std::uint16_t length_register,
        std::uint8_t one_count_value,
        std::uint16_t dac_register,
        std::uint8_t dac_value,
        std::uint16_t control_register,
        std::uint8_t status_mask
    ) {
        steamgb::Apu apu;
        apu.write(length_register, one_count_value);
        check(apu.read(0xFF26) == 0x70,
              "length writes while off do not power on the APU");
        power_on(apu);
        apu.write(dac_register, dac_value);
        apu.write(control_register, 0xC0);
        check((apu.read(0xFF26) & status_mask) != 0,
              "off-state length write is retained through trigger");
        apu.tick(8'192);
        check((apu.read(0xFF26) & status_mask) == 0,
              "off-state one-count length expires at the first length clock");
    };

    check_off_write(0xFF11, 0x3F, 0xFF12, 0x08, 0xFF14, 0x01);
    check_off_write(0xFF16, 0x3F, 0xFF17, 0x08, 0xFF19, 0x02);
    check_off_write(0xFF1B, 0xFF, 0xFF1A, 0x80, 0xFF1E, 0x04);
    check_off_write(0xFF20, 0x3F, 0xFF21, 0x08, 0xFF23, 0x08);
}

void test_cgb_post_boot_profiles() {
    steamgb::Apu cgb0(
        steamgb::Apu::kDefaultSampleRate, steamgb::Apu::HardwareMode::cgb
    );
    cgb0.write(0xFF30, 0x5A);
    cgb0.reset_cgb_post_boot(steamgb::CgbRevision::cgb0, false);
    check(cgb0.read(0xFF26) == 0xF0,
          "native CGB post-boot state has no active sound channel");
    check(cgb0.read(0xFF12) == 0xF3 && cgb0.read(0xFF24) == 0x77 &&
              cgb0.read(0xFF25) == 0xF3,
          "CGB post-boot sound registers use documented handoff values");
    check(cgb0.read(0xFF30) == 0x5A,
          "CGB0 reset preserves wave RAM because its boot ROM leaves it untouched");

    steamgb::Apu cgb(
        steamgb::Apu::kDefaultSampleRate, steamgb::Apu::HardwareMode::cgb
    );
    cgb.reset_cgb_post_boot(steamgb::CgbRevision::cgb_abcde, false);
    check(cgb.read(0xFF30) == 0x00 && cgb.read(0xFF31) == 0xFF,
          "later CGB boot ROMs leave their documented alternating wave pattern");

    steamgb::Apu compatibility(
        steamgb::Apu::kDefaultSampleRate, steamgb::Apu::HardwareMode::cgb
    );
    compatibility.reset_cgb_post_boot(
        steamgb::CgbRevision::cgb_abcde, true
    );
    check(compatibility.read(0xFF26) == 0xF1,
          "CGB compatibility boot handoff retains channel 1 activity");
}

void test_cgb_length_behavior_across_power_off() {
    steamgb::Apu apu(
        steamgb::Apu::kDefaultSampleRate, steamgb::Apu::HardwareMode::cgb
    );
    power_on(apu);
    apu.write(0xFF11, 0x3F);
    apu.write(0xFF16, 0x3F);
    apu.write(0xFF1B, 0xFF);
    apu.write(0xFF20, 0x3F);
    apu.write(0xFF26, 0x00);

    // CGB ignores length writes while off. Power-up clears the counters, so
    // the following triggers reload each channel to its maximum length.
    apu.write(0xFF11, 0x3F);
    apu.write(0xFF16, 0x3F);
    apu.write(0xFF1B, 0xFF);
    apu.write(0xFF20, 0x3F);
    apu.tick(1'048'576);
    power_on(apu);
    apu.tick(16'384); // next step clocks length; triggers won't get an extra tick

    apu.write(0xFF12, 0x08);
    apu.write(0xFF14, 0xC0);
    apu.write(0xFF17, 0x08);
    apu.write(0xFF19, 0xC0);
    apu.write(0xFF1A, 0x80);
    apu.write(0xFF1E, 0xC0);
    apu.write(0xFF21, 0x08);
    apu.write(0xFF23, 0xC0);

    apu.tick(8'192U + 62U * 16'384U);
    check((apu.read(0xFF26) & 0x0BU) == 0x0BU,
          "CGB off-state length writes are ignored and pulse/noise reload to 64");
    apu.tick(16'384);
    check((apu.read(0xFF26) & 0x0BU) == 0,
          "CGB pulse/noise maximum lengths expire after 64 clocks");
    apu.tick(191U * 16'384U);
    check((apu.read(0xFF26) & 0x04U) != 0,
          "CGB wave remains active through the final length count");
    apu.tick(16'384);
    check((apu.read(0xFF26) & 0x04U) == 0,
          "CGB wave expires after 256 length clocks");
}

void test_active_wave_ram_access_and_corruption() {
    steamgb::Apu apu;
    power_on(apu);
    for (std::uint16_t i = 0; i < 16; ++i) {
        apu.write(static_cast<std::uint16_t>(0xFF30U + i),
                  static_cast<std::uint8_t>(0x80U + i));
    }
    apu.write(0xFF1A, 0x80);
    apu.write(0xFF1D, 0xFE); // wave timer period = 4 T-cycles
    apu.write(0xFF1E, 0x87);
    apu.tick(9);
    check(apu.read(0xFF3F) == 0xFF, "DMG wave RAM is closed before the first fetch");
    apu.write(0xFF3F, 0x55);
    apu.tick(1);
    check(apu.read(0xFF3F) == 0x80,
          "active wave RAM read uses the fetched byte during its access window");
    apu.tick(1);
    check(apu.read(0xFF3F) == 0x80, "DMG fetch window lasts two T-cycles");
    apu.tick(1);
    check(apu.read(0xFF3F) == 0xFF,
          "active wave RAM is inaccessible outside the sample-fetch window");

    apu.tick(2);
    apu.write(0xFF3F, 0xA5); // aliases the byte being fetched, not FF3F
    apu.write(0xFF1A, 0x00);
    check(apu.read(0xFF31) == 0xA5,
          "active wave RAM writes target the channel's current byte");
    check(apu.read(0xFF3F) == 0x8F,
          "active wave RAM writes do not target the CPU-requested address");

    apu.write(0xFF1A, 0x80);
    apu.write(0xFF1E, 0x87);
    apu.tick(6 + 32 * 4);
    check(apu.read(0xFF3F) == 0x80, "wave wraps to byte zero without a startup delay");
    apu.tick(16 * 4);
    apu.write(0xFF1E, 0x87);
    check(apu.read(0xFF3F) == 0xFF, "retrigger closes the previous fetch window");
    apu.tick(10);
    check(apu.read(0xFF3F) == 0x80, "retrigger on a fetch does not corrupt wave RAM");
    apu.tick(4 - 2); // two ticks before the fetch of byte 1
    apu.write(0xFF1E, 0x87);
    apu.tick(10);
    check(apu.read(0xFF3F) == 0xA5, "early retrigger copies only the upcoming byte");
    apu.tick(15 * 4 - 2); // two ticks before the first fetch of byte 8
    apu.write(0xFF1E, 0x87); // DMG retrigger corruption copies bytes 8-11
    apu.write(0xFF1A, 0x00);
    check(apu.read(0xFF30) == 0x88 && apu.read(0xFF31) == 0x89 &&
              apu.read(0xFF32) == 0x8A && apu.read(0xFF33) == 0x8B,
          "active wave retrigger copies its aligned four-byte block to wave RAM start");
}

void test_cgb_active_wave_ram_access() {
    steamgb::Apu apu(
        steamgb::Apu::kDefaultSampleRate, steamgb::Apu::HardwareMode::cgb
    );
    power_on(apu);
    for (std::uint16_t i = 0; i < 16; ++i) {
        apu.write(static_cast<std::uint16_t>(0xFF30U + i),
                  static_cast<std::uint8_t>(0x80U + i));
    }
    apu.write(0xFF1A, 0x80);
    apu.write(0xFF1D, 0xFE);
    apu.write(0xFF1E, 0x87);
    check(apu.read(0xFF3F) == 0x80,
          "CGB active wave RAM aliases the byte currently used by channel 3");
    apu.tick(12);
    check(apu.read(0xFF3F) == 0x80,
          "CGB wave fetch phase keeps the prior byte visible at its reload edge");

    // Unlike DMG, CGB has no active-wave retrigger corruption.
    apu.tick(2);
    check(apu.read(0xFF3F) == 0x81,
          "CGB active wave RAM follows the channel's current fetch phase");
    apu.write(0xFF1E, 0x87);
    apu.write(0xFF1A, 0x00);
    check(apu.read(0xFF30) == 0x80 && apu.read(0xFF31) == 0x81 &&
              apu.read(0xFF32) == 0x82 && apu.read(0xFF33) == 0x83,
          "CGB wave retrigger does not copy or corrupt wave RAM");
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
    apu.tick(32'768);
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
    test_length_enable_extra_clock();
    test_frame_sequencer_phase_after_power_on();
    test_length_state_while_powered_off();
    test_power_off_preserves_pulse2_and_wave_lengths();
    test_length_register_writes_while_powered_off();
    test_cgb_post_boot_profiles();
    test_cgb_length_behavior_across_power_off();
    test_active_wave_ram_access_and_corruption();
    test_cgb_active_wave_ram_access();
    test_pulse_sweep();
    test_deterministic_samples_and_power_off();
    return failures == 0 ? 0 : 1;
}
