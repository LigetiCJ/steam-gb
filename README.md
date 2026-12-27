# Steam GB

Native C++20 Game Boy / Game Boy Color emulator runtime for macOS, Windows, and
Linux. The emulator core is being implemented from scratch. The current
foundation includes cartridge header parsing and ROM-only/MBC1/MBC2/MBC3/MBC5
banking, a deterministic normal-speed MBC3 RTC, an instruction-stepped SM83 CPU,
a DMG-first memory bus with basic timer/joypad support, and a standalone
RAM-address achievement-rule evaluator. A generated ROM now runs through the
CPU, bus, and DMG PPU to produce a test frame. The SDL runtime builds, loads a
generated ROM, and remains active in a basic launch smoke test. This is an
initial playable-path milestone, not a release compatibility claim: real-game
compatibility and interactive audio/video behavior still need validation.

## Build

Requirements:

- CMake 3.24 or newer
- A C++20 compiler
- SDL3 development package with its CMake package config

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Run with a user-provided ROM:

```sh
./build/steam-gb path/to/game.gb
```

The intended controls are the arrow keys for movement, **Z**/**X** for A/B,
**Backspace** for Select, and **Enter** for Start. A connected SDL game
controller maps its D-pad, South/East face buttons, Back, and Start buttons to
the same inputs. Steam is not required for single-player runtime use.

The SDL runtime loads the supplied cartridge, resets the CPU to DMG startup
state, paces CPU T-cycles against a steady clock at 4,194,304 cycles per second,
uploads completed 160x144 RGBA frames, and queues optional SDL3 APU audio.
Requires C++20 and SDL3's video, gamepad, and audio APIs; CGB emulation, save
persistence, and many mapper peripherals remain incomplete.

See [DESIGN.md](DESIGN.md) for architecture and milestones, and
[docs/REFERENCES.md](docs/REFERENCES.md) for hardware documentation.
Mapper coverage, research status, and validation strategy are tracked in
[docs/MAPPER_IMPLEMENTATION_PLAN.md](docs/MAPPER_IMPLEMENTATION_PLAN.md).
Steam app identity, achievements, packaging, and integration blockers are tracked
in [docs/STEAMWORKS_INTEGRATION_PLAN.md](docs/STEAMWORKS_INTEGRATION_PLAN.md).
PPU timing, rendering phases, and bus integration blockers are tracked in
[docs/PPU_IMPLEMENTATION_PLAN.md](docs/PPU_IMPLEMENTATION_PLAN.md).
Local test-ROM downloads and their license/redistribution notes are listed in
[test-roms/README.md](test-roms/README.md).
