// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/local_link.hpp"
#include "steamgb/memory_bus.hpp"
#include "support/simulated_steam_transport.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::uint16_t kOwn = 0xC000;
constexpr std::uint16_t kReceived = 0xC002;
constexpr std::uint16_t kEchoed = 0xC004;
constexpr std::uint16_t kDone = 0xC006;
constexpr std::uint16_t kControl = 0xC010;
constexpr unsigned kTrialsPerMode = 64;
constexpr unsigned kSliceDots = 8192;
constexpr unsigned kSlices = 24;
constexpr unsigned kSliceUs = 1953; // 8192 dots at 4.194304 MHz, rounded.
using Inputs = std::array<std::array<bool, kSlices>, 2>;

enum class Mode { dmg, cgb, cgb_fast, cgb_double_fast };
constexpr std::array kModes{Mode::dmg, Mode::cgb, Mode::cgb_fast, Mode::cgb_double_fast};

std::string_view mode_name(Mode mode) {
    switch (mode) {
    case Mode::dmg: return "DMG";
    case Mode::cgb: return "CGB standard";
    case Mode::cgb_fast: return "CGB fast";
    case Mode::cgb_double_fast: return "CGB double-speed fast";
    }
    return "unknown";
}

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

struct Fixture {
    std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("steamgb-link-echo-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::path path = directory / "echo.gb";

    Fixture() { require(std::filesystem::create_directory(directory), "cannot create test directory"); }
    ~Fixture() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        std::filesystem::remove(directory, ignored);
    }
};

void write_rom(const std::filesystem::path& path) {
    // Original SM83 fixture, entry at $0150. Both CPUs execute the same
    // program. The harness supplies only the SC mode, not any payload bytes.
    constexpr std::uint8_t program[]{
        0xF3,                                      // di
        0xF0, 0x04, 0x47,                         // b = DIV at this console's startup
        0x87, 0x80, 0xC6, 0x39,                   // a = 3*b + $39 (mod 256)
        0xEA, 0x00, 0xC0,                         // [$C000] = first number
        0x07, 0xEE, 0xA7, 0xEA, 0x01, 0xC0,       // [$C001] = rotate(a) xor $A7
        0xFA, 0x10, 0xC0, 0xCB, 0x47, 0x28, 0x08, // if external clock, skip startup wait
        0x01, 0x00, 0x04, 0x0B, 0x78, 0xB1, 0x20, 0xFB, // master waits for the late peer
        0x21, 0x00, 0xC0, 0x11, 0x02, 0xC0,       // hl = generated data; de = received data
        0xCD, 0x90, 0x01, 0xCD, 0x90, 0x01,       // exchange two bytes
        0x21, 0x02, 0xC0, 0x11, 0x04, 0xC0,       // hl = received data; de = echoed data
        0xCD, 0x90, 0x01, 0xCD, 0x90, 0x01,       // echo both received bytes
        0x3E, 0xA5, 0xEA, 0x06, 0xC0,             // mark that all four exchanges finished
        0x76, 0x18, 0xFD,                         // halt; jr back
        // $0190: transfer (HL++) -> SB, wait on SC.7, then SB -> (DE++).
        0xFA, 0x10, 0xC0, 0xCB, 0x47, 0x28, 0x05, // only the clock master adds a settling delay
        0x06, 0x30, 0x05, 0x20, 0xFD,
        0x2A, 0xE0, 0x01, 0xFA, 0x10, 0xC0, 0xE0, 0x02,
        0xF0, 0x02, 0xCB, 0x7F, 0x20, 0xFA,
        0xF0, 0x01, 0x12, 0x13, 0xC9
    };
    std::array<std::uint8_t, 0x8000> image{};
    image[0x100] = 0xC3; // jp $0150
    image[0x101] = 0x50;
    image[0x102] = 0x01;
    image[0x143] = 0x80; // Dual-mode cartridge.
    for (auto i = 0x134; i <= 0x14C; ++i) {
        image[0x14D] = static_cast<std::uint8_t>(image[0x14D] - image[i] - 1);
    }
    std::copy(std::begin(program), std::end(program), image.begin() + 0x150);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(image.data()), image.size());
    out.close();
    require(static_cast<bool>(out), "cannot write echo ROM");
}

struct Trial {
    std::array<unsigned, 2> launch_dot;
    unsigned master;
};

Trial next_trial(std::mt19937& random) {
    const auto first = static_cast<unsigned>(random() & 0xFFFFU);
    // Start at least one DIV increment apart, but before its 8-bit high byte
    // wraps a whole turn; the two input seeds are therefore always distinct.
    const auto stagger = static_cast<unsigned>(256 + random() % 12'032);
    Trial trial{{first, first + stagger}, static_cast<unsigned>(random() & 1U)};
    if (random() & 1U) std::swap(trial.launch_dot[0], trial.launch_dot[1]);
    return trial;
}

using Numbers = std::array<std::uint8_t, 2>;
using Exchange = std::array<Numbers, 2>;

class LinkRun {
public:
    LinkRun(const steamgb::Cartridge& rom, Mode mode, const Trial& trial)
        : cartridge_a_(rom), cartridge_b_(rom),
          a_(cartridge_a_, mode == Mode::dmg ? steamgb::Model::dmg : steamgb::Model::cgb),
          b_(cartridge_b_, mode == Mode::dmg ? steamgb::Model::dmg : steamgb::Model::cgb),
          cable_(a_, b_), cursor_(trial.launch_dot) {
        for (unsigned seat = 0; seat < 2; ++seat) {
            auto& bus = seat ? b_ : a_;
            if (mode == Mode::dmg) cpu_[seat].reset_dmg();
            else cpu_[seat].reset_cgb();
            if (mode == Mode::cgb_double_fast) {
                bus.write8(0xFF4D, 1);
                require(bus.handle_stop() && bus.double_speed(), "CGB speed switch failed");
            }
            bus.write8(0xFF04, 0);
            bus.write8(0xFF0F, 0);
            bus.write8(kControl, seat != trial.master ? 0x80 :
                (mode == Mode::cgb_fast || mode == Mode::cgb_double_fast ? 0x83 : 0x81));
            bus.tick(cursor_[seat] * (bus.double_speed() ? 2 : 1));
        }
    }

    bool done() {
        return a_.peek8(kDone) == 0xA5 && b_.peek8(kDone) == 0xA5;
    }

    void advance_to(unsigned dot) {
        // Step the lagging CPU, as the desktop local link does. Use PPU dots
        // as the shared time base even when a CPU is in double-speed mode.
        while (std::min(cursor_[0], cursor_[1]) < dot && !done()) {
            const unsigned seat = cursor_[1] < cursor_[0] ? 1 : 0;
            auto& bus = seat ? b_ : a_;
            const auto scale = bus.double_speed() ? 2U : 1U;
            const auto cycles = cpu_[seat].step(bus);
            require(cycles != 0, "CPU did not advance");
            cursor_[seat] += cycles / scale;
        }
    }

    void buttons(const std::array<bool, 2>& input) {
        a_.set_joypad_button(steamgb::MemoryBus::JoypadButton::a, input[0]);
        b_.set_joypad_button(steamgb::MemoryBus::JoypadButton::a, input[1]);
    }

    Exchange verify() {
        require(done(), "guest echo protocol timed out");
        const auto read = [](steamgb::MemoryBus& bus, std::uint16_t address) -> Numbers {
            return {bus.peek8(address), bus.peek8(address + 1)};
        };
        const auto a_numbers = read(a_, kOwn);
        const auto b_numbers = read(b_, kOwn);
        require(a_numbers[0] != a_numbers[1] && b_numbers[0] != b_numbers[1] &&
                    a_numbers[0] != b_numbers[0] && a_numbers[1] != b_numbers[1],
                "the generated numbers were not distinct within each console and across corresponding positions");
        require(read(a_, kReceived) == b_numbers && read(b_, kReceived) == a_numbers,
                "a console received the wrong pair of numbers");
        require(read(a_, kEchoed) == a_numbers && read(b_, kEchoed) == b_numbers,
                "a round-trip echo differed from the original pair");
        require(a_.take_serial_output() == std::vector<std::uint8_t>{
                    a_numbers[0], a_numbers[1], b_numbers[0], b_numbers[1]} &&
                b_.take_serial_output() == std::vector<std::uint8_t>{
                    b_numbers[0], b_numbers[1], a_numbers[0], a_numbers[1]},
                "wire output was not exactly four bytes per console in the expected order");
        require((a_.peek8(0xFF0F) & 8U) != 0 && (b_.peek8(0xFF0F) & 8U) != 0,
                "a console did not receive a serial interrupt");
        return {a_numbers, b_numbers};
    }

private:
    steamgb::Cartridge cartridge_a_;
    steamgb::Cartridge cartridge_b_;
    steamgb::MemoryBus a_;
    steamgb::MemoryBus b_;
    steamgb::LocalLinkCable cable_;
    std::array<steamgb::Cpu, 2> cpu_{};
    std::array<unsigned, 2> cursor_;
};

struct DelayedInput {
    unsigned slice;
    unsigned arrival_us;
    bool button;
};

// A test-only remote-peer model: each peer executes an identical local link
// pair, but cannot begin an emulated slice before receiving the other seat's
// input. Network delays affect wall time, never serial clock timing. This does
// not open sockets or exercise any Steam transport.
struct LatencyResult {
    Exchange numbers;
    unsigned completion_us;
    unsigned blocked_deliveries;
};

LatencyResult simulate_peer(const steamgb::Cartridge& rom, Mode mode, const Trial& trial, unsigned seat,
                             const Inputs& inputs,
                            unsigned one_way_us, unsigned jitter_us, std::mt19937& random) {
    std::array<DelayedInput, kSlices> incoming{};
    for (unsigned i = 0; i < incoming.size(); ++i) {
        const auto jitter = static_cast<unsigned>(random() % (jitter_us + 1));
        incoming[i] = {i, i * kSliceUs + one_way_us + jitter, inputs[1 - seat][i]};
    }
    std::sort(incoming.begin(), incoming.end(), [](const auto& left, const auto& right) {
        return left.arrival_us < right.arrival_us;
    });

    LinkRun run(rom, mode, trial);
    std::array<bool, kSlices> arrived{};
    std::array<bool, kSlices> remote_buttons{};
    unsigned next = 0;
    unsigned blocked = 0;
    for (const auto& packet : incoming) {
        arrived[packet.slice] = true;
        remote_buttons[packet.slice] = packet.button;
        if (!arrived[next]) ++blocked;
        while (next < arrived.size() && arrived[next]) {
            std::array<bool, 2> buttons{};
            buttons[seat] = inputs[seat][next];
            buttons[1 - seat] = remote_buttons[next];
            run.buttons(buttons);
            run.advance_to((next + 1) * kSliceDots);
            ++next;
            if (run.done()) return {run.verify(), packet.arrival_us, blocked};
        }
        if (next == arrived.size()) break;
    }
    throw std::runtime_error("simulated lockstep session timed out");
}

constexpr std::uint8_t kHelloMessage = 1;
constexpr std::uint8_t kInputMessage = 2;

std::vector<std::uint8_t> hello_message(const steamgb::Cartridge& rom, Mode mode, const Trial& trial) {
    constexpr std::uint32_t kSimulatedAppId = 1; // Fixture only; never sent to Steam.
    constexpr std::uint8_t kProtocolVersion = 1;
    std::vector<std::uint8_t> bytes{kHelloMessage, kProtocolVersion,
        static_cast<std::uint8_t>(mode), static_cast<std::uint8_t>(trial.master)};
    const auto append = [&](std::uint64_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
        }
    };
    append(kSimulatedAppId, 4);
    append(rom.rom_identifier(), 8);
    append(trial.launch_dot[0], 4);
    append(trial.launch_dot[1], 4);
    return bytes;
}

class SimulatedSteamPeer {
public:
    SimulatedSteamPeer(const steamgb::Cartridge& rom, Mode mode, const Trial& trial,
                       unsigned seat, const Inputs& inputs)
        : run_(rom, mode, trial), seat_(seat), inputs_(inputs[seat]), hello_(hello_message(rom, mode, trial)) {}

    void receive(const std::vector<std::uint8_t>& bytes) {
        if (state_ == State::waiting) {
            state_ = bytes == hello_ ? State::connected : State::rejected;
            return;
        }
        if (state_ != State::connected || run_.done()) return;
        if (next_ == kSlices || bytes.size() != 3 || bytes[0] != kInputMessage ||
            bytes[1] != next_ || bytes[2] > 1) {
            state_ = State::rejected;
            return;
        }
        remote_[next_] = bytes[2] != 0;
        std::array<bool, 2> buttons{};
        buttons[seat_] = inputs_[next_];
        buttons[1 - seat_] = remote_[next_];
        run_.buttons(buttons);
        run_.advance_to(++next_ * kSliceDots);
    }

    void disconnect() noexcept { state_ = State::disconnected; }
    [[nodiscard]] bool connected() const noexcept { return state_ == State::connected; }
    [[nodiscard]] bool rejected() const noexcept { return state_ == State::rejected; }
    [[nodiscard]] unsigned slices() const noexcept { return next_; }
    bool done() { return connected() && run_.done(); }

    Exchange verify(const Inputs& inputs) {
        require(done(), "simulated Steam peer did not finish");
        require(std::equal(remote_.begin(), remote_.begin() + next_, inputs[1 - seat_].begin()),
                "simulated Steam delivered the wrong remote inputs");
        return run_.verify();
    }

private:
    enum class State { waiting, connected, rejected, disconnected };

    LinkRun run_;
    unsigned seat_;
    const std::array<bool, kSlices>& inputs_;
    std::vector<std::uint8_t> hello_;
    std::array<bool, kSlices> remote_{};
    State state_ = State::waiting;
    unsigned next_{};
};

struct SteamSimulationResult {
    unsigned completion_us;
    unsigned retries;
    unsigned held_messages;
};

SteamSimulationResult run_simulated_steam(const steamgb::Cartridge& rom, Mode mode,
                                           const Trial& trial, const Inputs& inputs,
                                           steamgb::test::LinkImpairments latency, std::mt19937& random,
                                           const Exchange& expected) {
    steamgb::test::SimulatedSteamTransport transport(latency, random);
    SimulatedSteamPeer a(rom, mode, trial, 0, inputs);
    SimulatedSteamPeer b(rom, mode, trial, 1, inputs);
    const std::array peers{&a, &b};
    const auto hello = hello_message(rom, mode, trial);
    transport.send(0, 0, hello);
    transport.send(1, 0, hello);
    std::array<unsigned, 2> ready_us{};
    unsigned retries = 0;
    unsigned held = 0;
    for (const auto& message : transport.drain()) {
        auto& peer = *peers[message.receiver];
        peer.receive(message.bytes);
        require(peer.connected() && peer.slices() == 0, "simulated Steam handshake failed");
        ready_us[message.receiver] = message.arrival_us;
        retries += message.retried;
        held += message.held_for_order;
    }
    for (unsigned seat = 0; seat < peers.size(); ++seat) {
        for (unsigned slice = 0; slice < kSlices; ++slice) {
            transport.send(seat, ready_us[seat] + slice * kSliceUs,
                           {kInputMessage, static_cast<std::uint8_t>(slice),
                            static_cast<std::uint8_t>(inputs[seat][slice])});
        }
    }
    for (const auto& message : transport.drain()) {
        peers[message.receiver]->receive(message.bytes);
        require(a.connected() && b.connected(), "simulated Steam packet failed validation");
        retries += message.retried;
        held += message.held_for_order;
        if (a.done() && b.done()) {
            require(a.slices() == b.slices() && a.verify(inputs) == expected && b.verify(inputs) == expected,
                    "simulated Steam replicas did not match the direct link");
            return {message.arrival_us, retries, held};
        }
    }
    throw std::runtime_error("simulated Steam session timed out");
}

void test_simulated_session_rejection(const steamgb::Cartridge& rom, const Trial& trial) {
    const Inputs inputs{};
    const auto mode = Mode::cgb_double_fast;
    const auto hello = hello_message(rom, mode, trial);
    // Reject mismatched protocol, App ID, ROM ID, hardware mode, and timing.
    for (const auto offset : {1U, 4U, 8U, 2U, 16U}) {
        auto wrong = hello;
        wrong[offset] ^= 1;
        SimulatedSteamPeer peer(rom, mode, trial, 0, inputs);
        peer.receive(wrong);
        peer.receive({kInputMessage, 0, 0});
        require(peer.rejected() && peer.slices() == 0, "an incompatible simulated session advanced");
    }
    SimulatedSteamPeer peer(rom, mode, trial, 0, inputs);
    peer.receive(hello);
    peer.receive({kInputMessage, 0, 1});
    require(peer.connected() && peer.slices() == 1, "valid simulated session did not advance");
    peer.disconnect();
    peer.receive({kInputMessage, 1, 1});
    require(!peer.connected() && peer.slices() == 1, "a late message advanced after disconnect");

    SimulatedSteamPeer duplicate(rom, mode, trial, 0, inputs);
    duplicate.receive(hello);
    duplicate.receive({kInputMessage, 0, 1});
    duplicate.receive({kInputMessage, 0, 1});
    require(duplicate.rejected() && duplicate.slices() == 1, "a duplicate input advanced the session");
}

} // namespace

int main(int argc, char** argv) {
    std::uint32_t seed = 0x4C494E4BU; // Reproducible default; pass another seed for a fresh sweep.
    if (argc == 2) {
        const std::string_view value(argv[1]);
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), seed);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
            std::cerr << "Supply an unsigned decimal seed.\n";
            return 2;
        }
    } else if (argc > 2) {
        std::cerr << "Usage: steamgb_local_link_rom_tests [seed]\n";
        return 2;
    }

    std::cout << "Local-link ROM verification seed " << seed << '\n';
    try {
        const Fixture fixture;
        write_rom(fixture.path);
        std::string error;
        steamgb::Cartridge rom;
        if (!steamgb::Cartridge::load(fixture.path, rom, error)) {
            throw std::runtime_error("cannot load echo ROM: " + error);
        }
        std::mt19937 random(seed);
        std::bitset<256> coverage;
        for (const auto mode : kModes) {
            Exchange example{};
            Trial example_trial{};
            for (unsigned i = 0; i < kTrialsPerMode; ++i) {
                const auto trial = next_trial(random);
                try {
                    LinkRun run(rom, mode, trial);
                    run.advance_to(kSlices * kSliceDots);
                    const auto numbers = run.verify();
                    for (const auto& pair : numbers) for (auto number : pair) coverage.set(number);
                    if (i == 0) {
                        example = numbers;
                        example_trial = trial;
                    }
                } catch (const std::exception&) {
                    std::cerr << mode_name(mode) << " trial " << i << ", launch dots "
                              << trial.launch_dot[0] << '/' << trial.launch_dot[1]
                              << ", master " << trial.master << ": ";
                    throw;
                }
            }
            std::cout << mode_name(mode) << ": " << kTrialsPerMode << " exchanges and echoes passed"
                      << " (sample launch dots " << example_trial.launch_dot[0] << '/'
                      << example_trial.launch_dot[1] << ": A=" << +example[0][0] << ',' << +example[0][1]
                      << " B=" << +example[1][0] << ',' << +example[1][1] << ")\n";
        }
        std::cout << "Transmitted " << coverage.count() << " distinct byte values across all modes.\n";

        struct LatencyCase {
            unsigned a_to_b_us;
            unsigned b_to_a_us;
            unsigned jitter_us;
        };
        constexpr std::array latency_cases{
            LatencyCase{0, 0, 0}, LatencyCase{20'000, 35'000, 10'000},
            LatencyCase{200'000, 450'000, 150'000}, LatencyCase{1'000'000, 2'000'000, 500'000}
        };
        for (const auto latency : latency_cases) {
            unsigned worst_time = 0;
            unsigned blocked = 0;
            for (const auto mode : kModes) {
                for (unsigned repeat = 0; repeat < 4; ++repeat) {
                    const auto trial = next_trial(random);
                    Inputs inputs{};
                    for (auto& seat : inputs) for (auto& button : seat) button = (random() & 1U) != 0;
                    LinkRun baseline(rom, mode, trial);
                    baseline.advance_to(kSlices * kSliceDots);
                    const auto expected = baseline.verify();
                    const auto a = simulate_peer(rom, mode, trial, 0, inputs,
                                                 latency.b_to_a_us, latency.jitter_us, random);
                    const auto b = simulate_peer(rom, mode, trial, 1, inputs,
                                                 latency.a_to_b_us, latency.jitter_us, random);
                    require(a.numbers == expected && b.numbers == expected,
                            "latency changed the data exchanged by one of the peers");
                    worst_time = std::max({worst_time, a.completion_us, b.completion_us});
                    blocked += a.blocked_deliveries + b.blocked_deliveries;
                }
            }
            require(latency.jitter_us == 0 || blocked != 0, "jitter did not exercise out-of-order delivery");
            std::cout << "Simulated " << latency.a_to_b_us / 1000 << '/' << latency.b_to_a_us / 1000
                      << " ms one-way + up to " << latency.jitter_us / 1000
                      << " ms jitter: 16 sessions passed, " << blocked
                      << " out-of-order deliveries blocked, slowest echo "
                      << worst_time / 1000 << " ms simulated wall time.\n";
        }

        std::mt19937 steam_random(seed ^ 0x53544541U);
        test_simulated_session_rejection(rom, next_trial(steam_random));
        std::cout << "Simulated Steam rejected 5 handshake mismatches, duplicate input, and input after disconnect.\n";
        constexpr std::array steam_cases{
            steamgb::test::LinkImpairments{0, 0, 0},
            steamgb::test::LinkImpairments{20'000, 35'000, 10'000, 11},
            steamgb::test::LinkImpairments{200'000, 450'000, 150'000, 7},
            steamgb::test::LinkImpairments{1'000'000, 2'000'000, 500'000, 5}
        };
        for (const auto latency : steam_cases) {
            unsigned completion = 0;
            unsigned retries = 0;
            unsigned held = 0;
            for (const auto mode : kModes) {
                for (unsigned repeat = 0; repeat < 4; ++repeat) {
                    const auto trial = next_trial(steam_random);
                    Inputs inputs{};
                    for (auto& seat : inputs) for (auto& button : seat) button = (steam_random() & 1U) != 0;
                    LinkRun baseline(rom, mode, trial);
                    baseline.advance_to(kSlices * kSliceDots);
                    const auto results = run_simulated_steam(
                        rom, mode, trial, inputs, latency, steam_random, baseline.verify());
                    completion = std::max(completion, results.completion_us);
                    retries += results.retries;
                    held += results.held_messages;
                }
            }
            require(latency.drop_every == 0 || (retries != 0 && held != 0),
                    "simulated loss did not exercise retries and ordered delivery");
            std::cout << "Simulated Steam " << latency.a_to_b_us / 1000 << '/' << latency.b_to_a_us / 1000
                      << " ms one-way + up to " << latency.jitter_us / 1000
                      << " ms jitter: 16 sessions passed, " << retries << " simulated retries, "
                      << held << " messages held for order, slowest echo "
                      << completion / 1000 << " ms simulated wall time.\n";
        }
    } catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
