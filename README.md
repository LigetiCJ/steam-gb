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

The SDL runtime selects DMG or CGB from the cartridge header and starts from
the corresponding post-boot state. It paces emulation against the 4,194,304 Hz
base clock, uploads completed 160×144 RGBA frames, and queues optional SDL3
audio. CGB rendering, banked memory, speed switching, and VRAM DMA are
implemented. Some mid-scanline rendering and hardware quirks remain incomplete.

### Battery saves

Battery-backed RAM and MBC3 RTC state load automatically. The app prints the
per-ROM save path under the SDL user data directory and writes changes
atomically every five seconds and on clean exit. A running RTC catches up when
you reopen the game; a halted RTC stays halted.

Import a raw cartridge RAM dump with:

```sh
./build/steam-gb path/to/game.gb --import-save path/to/dump.sav
```

The dump must be the cartridge's exact RAM size. Raw imports don't contain RTC
state. If a save already exists, append `--replace-save` to explicitly replace
its RAM; the app keeps a numbered backup and preserves the RTC.

See [DESIGN.md](DESIGN.md) for architecture and milestones, and
[docs/REFERENCES.md](docs/REFERENCES.md) for hardware documentation.
Mapper coverage, research status, and validation strategy are tracked in
[docs/MAPPER_IMPLEMENTATION_PLAN.md](docs/MAPPER_IMPLEMENTATION_PLAN.md).
Publishing your own game? Start with the [Golden Path](docs/GOLDEN_PATH.md)
and the [worked examples](docs/examples/README.md). The
[technical Steam guide](docs/STEAM_DISTRIBUTION_GUIDE.md) covers App ID setup,
achievement wiring, and private beta testing.
PPU timing, rendering phases, and bus integration blockers are tracked in
[docs/PPU_IMPLEMENTATION_PLAN.md](docs/PPU_IMPLEMENTATION_PLAN.md).
Local test-ROM downloads and their license/redistribution notes are listed in
[test-roms/README.md](test-roms/README.md).
