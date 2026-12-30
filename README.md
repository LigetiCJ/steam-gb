# Steam GB

## Quick Start

1. Sign in to GitHub and open [the latest release](https://github.com/LigetiCJ/steam-gb/releases/latest).
   This repository is private, so your account needs access.
2. Download the asset for your system under **Assets** and extract it:

   | System | Download | Open |
   | --- | --- | --- |
   | Windows 64-bit | `steam-gb-windows-x64.zip` | `steam-gb.exe` |
   | macOS 11 or newer (Apple Silicon or Intel) | `steam-gb-macos-universal.zip` | `Steam GB.app` |
   | Linux 64-bit (Ubuntu 22.04 or equivalent/newer) | `steam-gb-linux-x64.tar.gz` | `steam-gb`, or run `./steam-gb` from the extracted folder |

3. In the file picker, choose a `.gb` or `.gbc` ROM that you have permission
   to use. The downloads include SDL3 but no games. You do not need Steam or
   build tools. You can also pass a ROM path directly,
   for example `./steam-gb "My Game.gbc"` on Linux or
   `.\steam-gb.exe "My Game.gbc"` in PowerShell.
4. Play with the **arrow keys**, **Z** (A), **X** (B), **Backspace** (Select),
   and **Enter** (Start), or plug in a gamepad. Battery saves load and save
   automatically.

On macOS the app is ad hoc signed and is not notarized. If macOS blocks a
download you trust, try opening it and then use **System Settings → Privacy &
Security → Open Anyway**. On Linux, if the desktop file picker is unavailable,
launch from a terminal with the ROM path as shown above.

## About

Native C++20 Game Boy / Game Boy Color emulator runtime for macOS, Windows, and
Linux, with a from-scratch emulator core. It runs both DMG and CGB games,
persists cartridge storage, and includes a standalone RAM-address achievement
rule evaluator. See the [mapper status](docs/MAPPER_IMPLEMENTATION_PLAN.md)
and [local ROM results](test-roms/README.md) for validated behavior and limits.

Generative AI was used in the development of this repository.

Original Steam GB source code, tests, tooling, and build scripts are licensed
under the [Apache License, Version 2.0](LICENSE). Bundled libraries and
third-party references keep their own licenses; see
[Third-party notices](THIRD_PARTY_NOTICES.md).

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
the corresponding post-boot state. Use `--model cgb` to run a monochrome
cartridge in CGB compatibility mode or `--model dmg` for a dual-mode game.
It paces emulation against the 4,194,304 Hz
base clock, uploads completed 160×144 RGBA frames, and queues optional SDL3
audio. Native CGB uses live background, window, and sprite fetches, with
banked memory, speed switching, VRAM DMA, and audio PCM register reads.
The default CGB raster profile matches all 27 available CPU CGB-C Mealybug
reference images in monochrome-cartridge compatibility mode.

M161 and Wisdom Tree images need `--mapper m161` or `--mapper wisdom-tree`.
Use `--mapper mbc30` when the board is known but its header does not declare
expanded capacity. For MBC7 tilt games, the controller's right stick supplies
the accelerometer input; compatible controllers also receive cartridge rumble.

### Battery saves

Battery-backed RAM, EEPROM, flash, and RTC state load automatically. The app prints the
per-ROM save path under the SDL user data directory and writes changes
atomically every five seconds and on clean exit. A running RTC catches up when
you reopen the game; a halted RTC stays halted.

Import a raw cartridge RAM dump with:

```sh
./build/steam-gb path/to/game.gb --import-save path/to/dump.sav
```

The dump must match the cartridge's RAM size (EEPROM size for MBC7 and TAMA5).
If a save already exists, append `--replace-save` to explicitly replace
its RAM or EEPROM; the app keeps a numbered backup and preserves RTC and MBC6
flash state.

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
