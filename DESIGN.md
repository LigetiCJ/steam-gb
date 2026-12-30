# Steam GB — Design Proposal

## Summary

Steam GB is a Game Boy and Game Boy Color emulator runtime that game developers
can bundle as a separate instance with each Steam game. It has native builds for
macOS, Windows, and Linux, runs the developer's ROM, and uses that game's
Steamworks app identity for achievements, controller support, cloud saves, and
future online link-cable play.

The emulator does not distribute commercial ROMs or copyrighted Nintendo boot
ROMs. Its default startup path emulates the boot sequence without requiring a
boot ROM.

## Product goals

- Play Game Boy (DMG) and Game Boy Color (CGB) games accurately, targeting all
  documented cartridge mapper families and known variants.
- Build and run natively on macOS, Windows, and Linux from a shared codebase.
- Support single-ROM product builds, battery-backed saves, and configurable
  controls, including importing battery saves read from physical cartridges.
- Integrate cleanly with each bundled game's Steam app, including Steam
  Deck/controller use.
- Provide a Steamworks link-cable integration point; network play is initially
  stubbed while the protocol is designed and tested.
- Let newly developed ROMs expose achievement signals through a documented RAM
  interface, with Steam achievement profiles supplied by game developers.

### Hardware-faithful play

Games are played as they would be on the original hardware. Save states and
rewind are out of scope. Progress persists through each game's own save system,
using the cartridge's emulated persistent storage.

### Non-goals for the initial release

- Distributing ROMs, BIOS files, or game artwork without permission.
- Supporting Game Boy Advance or other systems.
- Arbitrary, dynamically created Steam achievements. A game's achievements
  must be defined for the Steam app that owns them in advance.
- Netplay for every game in the first multiplayer release; initial support
  targets games using the standard serial link interface.

## Proposed architecture

```text
Steam GB application
├── Frontend
│   ├── Settings, game view, overlays
│   ├── Input mapping and Steam Input
│   └── Audio, video scaling, and accessibility
├── Emulator core
│   ├── CPU, memory bus, timers, interrupts
│   ├── PPU/video, APU/audio, DMA
│   ├── Cartridge mapper modules and mapper peripherals
│   └── Serial/link port
├── Services
│   ├── Cartridge save manager
│   ├── Achievement rules and Steam stats adapter
│   ├── Per-game cartridge save paths for Steam Auto-Cloud
│   └── Multiplayer session and virtual link cable
└── Platform layer
    ├── Steamworks SDK
    └── Windowing, graphics, and audio backend
```

Keep the emulator core independent of Steam and the UI. It should expose a
small, deterministic interface for stepping emulation, reading video/audio,
handling input, reading and restoring persistent cartridge data, and observing
serial-port transitions.
This keeps testing possible without Steam and makes multiplayer and achievements
consumers of emulator events rather than special cases inside the CPU.

### Suggested technology

- **C++20** for the application and a newly implemented emulator core, with the
  official Steamworks SDK's platform-specific redistributables for Steam APIs.
- **SDL3** for cross-platform windowing, audio, and non-Steam input; Steam Input
  remains the preferred controller mapping layer when running under Steam.
- **CMake** for a shared build definition and native build presets/toolchains for
  each supported operating system.
- **SDL3** for the in-game settings menu and nearest-neighbor scaling. A
  product ships one approved ROM and opens directly into that game.
- Implement the GB/GBC core from scratch. Keep hardware components modular and
  validate each against public hardware documentation and test suites. Do not
  include copyrighted boot ROMs or commercial ROMs.

## Core behavior

The core should model DMG and CGB modes, cartridge banking, mapper peripherals,
timers, interrupts, serial transfers, audio channels, and persistent cartridge
memory. Prefer cycle-aware execution: accurate timing and future serial link
play depend on events occurring at the right point in emulated time.

### Cartridge mapper coverage

Treat cartridge hardware as a separate mapper/peripheral layer behind the
emulated address bus. Each mapper handles its bank registers, memory windows,
and any attached hardware; it must not add mapper-specific behavior to the CPU.
Keep mapper identification data-driven where headers are ambiguous, with
developer/user overrides for unusual homebrew or multicart dumps. Never silently
run an unknown mapper as ROM-only.

The compatibility target is every known/documented mapper family and variant:

- No-MBC ROM and ROM+RAM cartridges.
- MBC1, including large-ROM wiring and MBC1M multicarts.
- MBC2, including its built-in 512×4-bit RAM.
- MBC3 and MBC30, including RTC and expanded bank sizes.
- MBC5, including 9-bit ROM banking and rumble variants.
- MBC6, including independently banked windows and flash.
- MBC7, including serial EEPROM and accelerometer behavior.
- MMM01 and M161 multicart mappers.
- HuC1 and HuC3, including their IR/RTC-related behavior.
- Pocket Camera and TAMA5 cartridges, including their mapper-specific
  registers and attached devices.
- Other documented or reported mapper variants such as EMS, Wisdom Tree, and
  Bung multicarts.

MBC4 has no known released cartridges and some reported variants are
incompletely documented. Keep these in the mapper research/compatibility
catalog; implement them when behavior can be grounded in reliable documentation
or tests rather than inventing hardware behavior. Mapper support is a release
goal, delivered in stages—not a claim that every mapper is supported in the
first playable build.

See [`docs/MAPPER_IMPLEMENTATION_PLAN.md`](docs/MAPPER_IMPLEMENTATION_PLAN.md)
for the mapper inventory, uncertainty notes, proposed mapper boundary, phases,
and test matrix.
See [`docs/PPU_IMPLEMENTATION_PLAN.md`](docs/PPU_IMPLEMENTATION_PLAN.md) for
PPU timing/rendering phases, the proposed bus interface, and current blockers.

Where the hardware has a physical peripheral, emulate its bus-visible behavior
behind a small device interface. Examples include RTC clocks, EEPROM/flash,
accelerometer input, camera image input, rumble output, and infrared. Host
devices may have simple configurable inputs/outputs, but core behavior must
remain deterministic when no host device is attached.

Use cartridge header metadata for display names and hardware hints. Treat ROM
paths and metadata as untrusted
input. A ROM's hash may be used for save naming or matching a curated achievement
profile, but should not be uploaded by default.

### Saves

- Persist only cartridge-backed data, such as battery RAM, EEPROM, flash, and RTC data.
- Use per-ROM save directories with collision-resistant identifiers and retain
  the original filename for display.
- Allow users to import persistent save data read from a physical cartridge
  using a file produced by a ROM/save dumper. Hardware communication is out of
  scope; users are responsible for obtaining the file from their device.
- Before importing, show the detected cartridge/game identity and destination,
  validate save size and cartridge type where possible, and create a backup of
  any existing emulator save. Never silently replace newer local or cloud data.
- Provide manual import of common raw save files.
- Support mapper-aware save formats for battery RAM and, when applicable,
  EEPROM/flash and RTC data. Import only data represented in the selected file
  format; explain when a dump contains RAM but not RTC state.
- Write saves atomically, and avoid overwriting a newer local save with an older
  cloud copy.
- Product builds can use Steam Auto-Cloud for cartridge saves only. Keep
  settings, lock files, recovery copies, and imported files outside the sync
  pattern. Keep recovery copies when a save changes during play.

## Steam integration

Initialize Steamworks only when the game is launched through Steam; provide a
clear standalone mode if feasible. Isolate API calls behind adapters so failure
to initialize Steam does not prevent ordinary emulation.

- **Achievements / stats:** Define achievement API names in Steamworks for this
  app. A RAM-watch service resolves the loaded game's achievement profile and
  evaluates its declared address/value conditions. A rules engine translates
  matches into achievement events; a Steam adapter maps those events to
  pre-registered API names and calls `ISteamUserStats`. Calls are idempotent,
  asynchronous, and do not block emulation.
- **Achievement ownership:** Steam achievements are scoped to a Steam App ID;
  the emulator cannot dynamically create achievements or unlock them for an
  unrelated developer's app. Each Steam game bundles its own runtime instance
  and launches under its own App ID; its achievement API names must be
  pre-registered under that App ID.
- **Game profiles:** Product builds verify the approved ROM and compile in
  the profile that maps RAM conditions to pre-registered Steam API names.
  Standalone builds can load local-only profiles. Profiles are validated data;
  they are not executable plugins or proof against cheating.
- **Steam Input:** SDL gamepad emulation and remappable controls work without a
  dedicated action manifest. Publishing an official configuration and testing
  it on Steam Deck requires the product's Steamworks setup.
- **Steam Cloud:** Configure Auto-Cloud around the per-App-ID cartridge save
  directory. Keep local backups and preserve unsaved cartridge data on conflicts.
- **Presence/invites:** Reserve a Steam integration boundary for future lobby
  invites. The initial link-cable service will be stubbed and must not claim to
  provide online multiplayer until implemented.

Steamworks requires a Steamworks partner account, an app configuration, and
achievement/stat definitions for each game before these features can be tested
end to end.
Use the SDK library and packaging conventions for each target; Steamworks
initialization and ordinary emulation must fail gracefully when Steam is
unavailable.

See [`docs/STEAMWORKS_INTEGRATION_PLAN.md`](docs/STEAMWORKS_INTEGRATION_PLAN.md)
for app identity, SDK packaging, achievement lifecycle, and Steamworks blockers.

## Native platform support

Maintain one shared application and emulator codebase with native builds for
macOS, Windows, and Linux. Platform-specific code should be isolated behind
small interfaces for paths, window integration, and packaging rather than
forking emulator behavior.

- **macOS:** Package as a signed app bundle for distribution; plan for code
  signing and notarization. Decide and document supported Intel/Apple Silicon
  architectures and minimum macOS version.
- **Windows:** Package the native executable with required runtime and
  Steamworks redistributable files; test controller and audio device changes.
- **Linux:** Build and test on the Steam-supported Linux runtime environment;
  document any system-library requirements and validate on Steam Deck.
- Keep rendering, audio, input, and filesystem dependencies available on all
  three platforms. Avoid making a graphics backend or filesystem behavior a
  hidden platform requirement.
- Use CI to build all three targets and run shared core/unit tests on each.
  Add platform smoke tests for startup, ROM loading, audio, save paths,
  controllers, and Steam initialization.

The project should define minimum OS versions and CPU architectures before
release. “Native” means the application is built for and runs on the target OS;
Windows compatibility layers on Linux are not a substitute for a Linux build.

## Multiplayer: virtual link cable

Multiplayer means linking two emulator instances, not streaming one player's
screen or sharing ROM files. Each peer loads its own local copy of a compatible
game. A Steam lobby coordinates discovery and invites; Steam Networking Sockets
provides authenticated peer-to-peer transport and relay support.

The future protocol should exchange the emulated serial cable's clock/data
transitions, tagged with emulated cycle numbers, plus periodic session state for
validation. The link session negotiates protocol version, game/cartridge
identity, hardware mode, and timing settings. It must not transmit ROM contents.

Use deterministic lockstep with a configurable input/serial-event delay.
Pause forward progress when a peer falls behind, and end the link session if
the peers diverge or time out. Define explicit host/guest ownership for starting
and ending a session. Do not accept arbitrary network data as emulator state.

Multiplayer testing needs a deterministic core: the same ROM, inputs, and
cycle-stamped serial events should produce the same emulated state on both peers.
State hashes can detect divergence, but should not be treated as proof that a
ROM is safe or authentic.

## ROM achievement interface

Game developers define achievement conditions in a profile as flexible
address/value rules with explicit combination semantics (for example, all
conditions must match, or any one may match), widths, and comparison operators.
Numeric address examples are illustrative; profiles may watch any valid address
in the emulated Game Boy address space, not host-process memory.
Achievement state should normally live in WRAM (`$C000–$DFFF`), cartridge RAM
(`$A000–$BFFF`, when present and enabled), or HRAM (`$FF80–$FFFE`).
`$3000` is in the cartridge ROM/MBC-control range, not RAM; profiles may inspect
mapped values there if explicitly intended, but it should not be used as a
mutable achievement flag. Define edge/sequence semantics so rules trigger
predictably, and document that watched locations are part of the developer's
game contract.

A profile should declare at minimum:

- A stable game identifier and supported ROM hash/revision(s).
- One or more address/value conditions, including memory region, width,
  comparison operator, and whether conditions combine with AND or OR.
- The corresponding pre-registered Steam achievement API name.
- Edge/sequence semantics, reset behavior, and any required duration.
- Display metadata and an optional profile version.

The game/profile contract should make achievement conditions deliberate and
repeatable. The emulator must handle repeated matches idempotently, reject
unknown achievement API names, and avoid retriggering on every frame while a
value remains set. Unlocks should be deduplicated per Steam account, app, and
profile, including across sessions or after importing an older cartridge save.
RAM-based achievements are not cheat-proof: memory editing or a
modified emulator can forge them, so the feature is suitable for casual
achievements, not competitive verification.

Achievements are a platform-level feature, so users should be able to see what
is tracked and disable tracking. Do not silently upload ROM identifiers,
gameplay histories, or save files. A profile catalog should document its
matching policy, regional/revision coverage, and source.

## Testing strategy

- Unit-test CPU instructions, flags, timers, memory mapping, cartridge banking,
  interrupts, and serial behavior.
- Run established public GB/GBC CPU, timing, and mapper test ROM suites (such
  as Mooneye, Blargg, and mapper-specific tests) where their licenses permit use
  in development.
- Maintain a compatibility matrix across representative DMG/CGB games and
  every supported mapper and mapper peripheral, including header variants.
- Test cartridge save data, RTC behavior, persistence across launches, and interrupted writes.
- Test manual save-file import, invalid or mismatched save files, and existing
  save backup/restore.
- Test Steam initialization failure, offline achievement queuing, cloud
  conflicts, controller remapping, and Steam Deck operation.
- Test multiplayer on localhost, normal home networks, packet loss, latency,
  disconnect/reconnect, and mismatched game revisions.
- Keep ROM test assets out of release packages unless redistribution is
  explicitly permitted.

## Delivery milestones

1. **Project foundation:** Build system, platform abstraction, Steamworks
   initialization, CI, and a minimal application shell.
2. **Playable single-player:** DMG CPU/memory/timing, video/audio, input,
   cartridge loading, common mappers, battery saves, and a compatibility test
   harness.
3. **Mapper and CGB completeness:** CGB features, the remaining documented
   mapper families/variants and peripherals, mapper-aware save-file import,
   in-game settings, Steam Input validation, and Steam Auto-Cloud for cartridge saves.
4. **Achievements:** Publish the flexible RAM-watch profile format/tooling,
   register each game's Steam API names, verify opt-out, offline behavior, and
   deduplication across sessions, and document the integration.
5. **Link-cable integration:** Add the Steamworks transport behind the existing
   serial boundary; keep it stubbed until the protocol and multiplayer tests
   are ready.
6. **Release hardening:** licensing and provenance review, compatibility
   reporting, accessibility, performance, privacy review, macOS signing and
   notarization, Windows packaging, Linux runtime validation, and Steam Deck
   testing.

## Key risks and decisions

| Risk / decision | Mitigation |
| --- | --- |
| Core and complete mapper accuracy are a large effort | Implement from scratch in hardware-focused milestones; establish per-mapper test gates and a public compatibility matrix early. |
| Steam achievements are scoped to an App ID and cannot be created dynamically per ROM | Decide whether achievements belong to Steam GB or to each developer's own Steam app; register API names in that app before release. |
| ROM RAM can be modified or spoofed | Treat RAM-watch unlocks as casual achievements, not anti-cheat or competitive proof. |
| ROM ownership and redistribution | Load user-provided ROMs; ship no commercial ROMs or copyrighted boot ROMs. |
| Link timing and network latency | Keep serial events cycle-aware; start with lockstep and measure real network behavior. |
| Steamworks availability and review | Keep Steam-specific services isolated and ordinary single-player usable without Steam. |
| Save/cloud conflicts | Atomic local writes, versioned formats, backups, and explicit conflict resolution. |

## Confirmed implementation decisions

- Each Steam game bundles its own emulator runtime instance and uses its own
  Steam App ID.
- Implement the emulator core from scratch.
- Support macOS (Intel and Apple Silicon), Windows x64, and Linux x86_64,
  including Steam Deck validation; choose minimum OS versions before release.
- Achievement profiles are both developer-bundled and user-importable, with
  flexible address/value conditions.
- Save import is file-based only; direct dumper hardware support is out of
  scope.
- Steamworks link-cable networking is stubbed initially and implemented later.
- Use C++20, SDL3, and CMake; preserve offline single-player use.
