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

3. Use a `.gb` or `.gbc` ROM that you have permission to use. Current builds
   can [open a ROM beside the emulator automatically](#bundling-a-rom);
   otherwise, choose one in the file picker. Downloads include SDL3 but no
   games. You do not need Steam or build tools. You can also pass a ROM path directly,
   for example `./steam-gb "My Game.gbc"` on Linux or
   `.\steam-gb.exe "My Game.gbc"` in PowerShell.
4. Play with the **arrow keys**, **Z** (A), **X** (B), **Backspace** (Select),
   and **Enter** (Start), or plug in a gamepad. Battery saves load and save
   automatically.

On macOS the app is ad hoc signed and is not notarized. If macOS blocks a
download you trust, try opening it and then use **System Settings → Privacy &
Security → Open Anyway**. On Linux, if the desktop file picker is unavailable,
launch from a terminal with the ROM path as shown above.

## Use and liability disclaimer

Steam GB is intended for new game projects. Do not use it to add an existing
game to Steam without explicit legal consent from the original owners of the
applicable intellectual property or content, or from their authorized
representatives.

Users are responsible for obtaining permission and complying with applicable
law and Steam's terms. To the fullest extent permitted by law, the Steam GB
developers are not liable for actions taken by users of the emulator.

**Steam and Valve disclaimer:** Steam GB is an independent project. It is not
verified by, affiliated with, endorsed by, or otherwise associated with Steam
or Valve Software in any way.

## Bundling a ROM

Place your `.gb` or `.gbc` beside the executable (beside `Steam GB.app` on
macOS). With no command-line ROM path, Steam GB opens the first ROM in
filename order. The search is limited to that directory.

To choose a specific ROM or place it in a subfolder, put a UTF-8 file called
`steamapp.ini` beside the emulator:

```ini
rom=games/My Game.gbc
```

Relative paths are resolved from the directory containing `steamapp.ini`.
A command-line ROM path takes priority. If the config names a missing ROM,
Steam GB reports the error rather than opening a different game. If there
is no config and no nearby ROM, it opens the file picker.

`steamapp.ini` selects content. Steamworks' development-only
`steam_appid.txt` contains the numeric App ID and should stay out of depots.

For distribution, use the [single-ROM product build](docs/STEAM_DISTRIBUTION_GUIDE.md#3-build-the-single-rom-product).
It opens the compiled game's approved ROM directly. Steamworks is optional;
the product can be built and played entirely offline.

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

In current builds, press **F1**, an unmapped right-stick click, or Guide
(when delivered to the game) to
remap keyboard and controller buttons, set volume or scaling, toggle
fullscreen, and opt out of achievement tracking. Settings persist locally.
Standalone builds can read [local achievement profiles](docs/STEAM_DISTRIBUTION_GUIDE.md#test-profiles-without-steam)
and keep unlocked IDs locally.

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

Steam GB preserves the original hardware's play experience: progress is
saved through the game's own save system. Emulator save states and rewind are
out of scope.

Import a raw cartridge RAM dump with:

```sh
./build/steam-gb path/to/game.gb --import-save path/to/dump.sav
```

The dump must match the cartridge's RAM size (EEPROM size for MBC7 and TAMA5).
If a save already exists, append `--replace-save` to explicitly replace
its RAM or EEPROM; the app keeps a numbered backup and preserves RTC and MBC6
flash state.

Use `--import-battery path/to/battery.sgb` to restore a complete cartridge
save for the same ROM. Add `--replace-save` to back up and replace an existing
file. If the save changes externally during play, Steam GB tries to preserve
the unsaved cartridge data as `battery-recovery*.sgb` instead of overwriting the
other copy.

### Local link cable (experimental)

Run `steam-gb --local-link` with a bundled game, or pass
`steam-gb path/to/game.gbc --local-link` to a standalone build. The two screens
run the same ROM with independent cartridge saves. Player two uses a second
controller or **WASD**, **F**/**G** (A/B), **Q** (Select), and **E** (Start).
Only player one's audio is played. Enter the game's own link mode on both
screens. The CPUs interleave at instruction boundaries, so timing-sensitive
games may differ from a physical cable. This mode does not use Steam or the
network.

## Documentation

### Bundling and publishing a game

- [Bundling a ROM](#bundling-a-rom) — automatic ROM selection and `steamapp.ini`.
- [Steam publishing walkthrough](docs/GOLDEN_PATH.md) — from testing your game locally to a Steam beta.
- [Steam distribution and achievements guide](docs/STEAM_DISTRIBUTION_GUIDE.md) — App IDs, achievement setup, and depot verification.
- [Worked publishing examples](docs/examples/README.md) — sample achievement rules and local test setup.
- [Publisher handoff](docs/examples/PUBLISHER_HANDOFF.md) — release checklist and files to share with your developer.
- [Steamworks integration plan](docs/STEAMWORKS_INTEGRATION_PLAN.md) — SDK integration and per-game release boundaries.

### Emulator development

- [Design and milestones](DESIGN.md) — architecture, scope, and development roadmap.
- [Cartridge mapper coverage](docs/MAPPER_IMPLEMENTATION_PLAN.md) — supported boards, peripherals, and known limits.
- [PPU implementation plan](docs/PPU_IMPLEMENTATION_PLAN.md) — rendering, timing, and memory access.
- [Test ROMs and results](test-roms/README.md) — local test assets, compatibility results, and redistribution terms.
- [Hardware reference index](docs/REFERENCES.md) — sources used to implement and verify the emulator.
- [Third-party notices](THIRD_PARTY_NOTICES.md) — licenses for bundled libraries and reference material.

### Pan Docs hardware reference excerpts

- **CPU and bus:** [Instruction set](docs/reference/pandocs/CPU_Instruction_Set.md),
  [Registers and flags](docs/reference/pandocs/CPU_Registers_and_Flags.md),
  [Memory map](docs/reference/pandocs/Memory_Map.md),
  [Interrupts](docs/reference/pandocs/Interrupts.md),
  [Timers and divider](docs/reference/pandocs/Timer_and_Divider_Registers.md),
  [Power-up sequence](docs/reference/pandocs/Power_Up_Sequence.md)
- **Graphics:** [LCD control](docs/reference/pandocs/LCDC.md),
  [LCD status](docs/reference/pandocs/STAT.md),
  [Tile data](docs/reference/pandocs/Tile_Data.md),
  [Tile maps](docs/reference/pandocs/Tile_Maps.md),
  [OAM DMA](docs/reference/pandocs/OAM_DMA_Transfer.md)
- **Cartridges:** [Cartridge header](docs/reference/pandocs/The_Cartridge_Header.md),
  [Memory bank controllers](docs/reference/pandocs/MBCs.md),
  [MBC1](docs/reference/pandocs/MBC1.md)
- **Audio, input, and color hardware:** [Audio registers](docs/reference/pandocs/Audio_Registers.md),
  [Joypad input](docs/reference/pandocs/Joypad_Input.md),
  [Serial link cable](docs/reference/pandocs/Serial_Data_Transfer_Link_Cable.md),
  [CGB registers](docs/reference/pandocs/CGB_Registers.md)
