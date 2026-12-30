# Development test ROMs

These are development-only test assets. They are not loaded automatically,
compiled into the emulator, or copied into Steam depots/releases. The downloads
live under `test-roms/assets/`; that directory is ignored by Git to avoid
committing test binaries by accident.

## Downloaded suites

- **Mooneye Test Suite** — latest prebuilt archive available on 2026-12-27:
  `mts-20260714-0944-31510e1` (upstream build dated 2026-07-14). Extracted under
  `assets/mooneye/mts-20260714-0944-31510e1/`; includes acceptance tests,
  PPU/timer/interrupt tests, mapper tests, and symbols. MIT license is included
  in the extracted suite.
  Source: <https://github.com/Gekkio/mooneye-test-suite>
  Builds: <https://gekkio.fi/files/mooneye-test-suite/>
- **dmg-acid2 v1.0** — `assets/dmg-acid2/dmg-acid2.gb`. MIT license is included
  beside the ROM.
  Source/release: <https://github.com/mattcurrie/dmg-acid2/releases/tag/v1.0>
- **Mealybug Tearoom Tests** — `assets/mealybug/roms/` contains the extracted
  PPU timing test ROMs. MIT license is included at `assets/mealybug/LICENSE`.
  Source: <https://github.com/mattcurrie/mealybug-tearoom-tests>
- **CGB-acid2 v1.1** — `assets/cgb-acid2/cgb-acid2.gbc`, with its MIT license.
  Source/release: <https://github.com/mattcurrie/cgb-acid2/releases/tag/v1.1>
- **MagenTests** — MIT-licensed source and `hardware.inc` submodule are under
  `assets/magentests/source/`; eight CGB/mapper test ROMs were built with the
  installed RGBDS and are under its `build/` directory. This includes CGB
  BG/OBJ priority, OAM priority, HBlank DMA, KEY0 lock, LCD-off state, and
  MBC1/3/5 out-of-bounds RAM tests.
  Source: <https://github.com/alloncm/MagenTests>
- **rtc3test v004** — `assets/rtc3test/rtc3test.gb`. The upstream repository
  is Unlicense.
  Source/release: <https://github.com/aaaaaa123456789/rtc3test/releases/tag/v004>
- **MBC3 bank tester source** — `assets/mbc3-tester/mbctest.zip` is a source-only
  archive; the upstream repository has no declared license and the archive does
  not contain a built ROM. It is kept locally for reference and is not
  redistributed.
  Source: <https://github.com/EricKirschenmann/MBC3-Tester-gb>
- **Blargg's GB Test ROMs** — local-only snapshot at commit
  `c240dd7d700e5c0b00a7bbba52b53e4ee67b5f15`, extracted under
  `assets/blargg/gb-test-roms-master/`. Useful groups include `cpu_instrs`,
  `instr_timing`, `mem_timing`, `oam_bug`, and `dmg_sound`.
  Source: <https://github.com/retrio/gb-test-roms>

## Blargg license status

Blargg's `retrio/gb-test-roms` repository currently has no declared repository
license (`license: null` in GitHub's repository metadata). These files are
present only for the user's local development/testing request. Do not commit
them, redistribute them, bundle them, or include them in releases without
permission from the rights holder.

## Usage notes

- Build the optional Mooneye result-marker runner with
  `-DSTEAMGB_BUILD_ROM_TEST_RUNNER=ON`, then run
  `build/steamgb-mooneye-runner path/to/test.gb`. It watches the documented
  `LD B,B` breakpoint and Fibonacci pass/fail register signatures. Use
  `--model dmg|dmg0|mgb|sgb|sgb2|cgb|agb` to select a post-boot profile
  and `--cgb-revision cgb0|cgbABCDE` to select a CGB divider phase. SGB and AGB
  profiles cover boot handoff, not full emulation of those consoles.
- `build/steamgb-serial-rom-runner path/to/test.gb [cycle-limit]` captures SB/SC
  text and Blargg's optional `$A000` status/signature. The serial device currently
  models a disconnected peer (incoming bits are high) or explicitly supplied
  external clock edges, not online/local link partners.
- The current build does not automatically run these ROMs. The optional
  Mooneye and serial runners recognize their respective result protocols. Tests
  requiring a serial link, a hardware model other than DMG, or model-specific
  boot behavior should not be counted as DMG failures without adapting their
  documented expectations.
- Select `--model cgb` to run CGB-only ROMs or to run a monochrome ROM in
  CGB compatibility mode. The default CGB raster profile is CPU CGB-C. Use
  `steamgb-render-rom-frame <rom> breakpoint <output.ppm>` for screenshot
  tests that signal completion with `LD B,B`. For CGB-D raster references,
  pass `--model cgb --cgb-revision cgbD` to the frame renderer.
- Mealybug tests specifically exercise mid-mode-3 effects. The PPU fetches
  map entries and bitplanes for BG/window and OBJ during the scanline and
  samples palette and layer controls at pixel output. Final composition
  still happens at the end of mode 3.
- `dmg-acid2` is a useful visual test, but no screenshot comparison is wired
  into CTest yet.
- Preserve applicable upstream notices if test material is ever redistributed.
  The no-license Blargg/MBC3 tester assets must not be redistributed without
  permission. All test assets must remain separate from product ROMs and
  customer content.

## Verification snapshot (2026-12-29)

- **Mooneye `mts-20260714-0944-31510e1`:** 75/75 acceptance, 28/28 mapper,
  and 8/8 `misc` ROMs pass with their documented hardware profiles. This
  includes the full 12-ROM PPU acceptance group. `manual-only`, `utils`, and
  `madness` are separate from these result-marker suites.
- **Mooneye visual tests:** `sprite_priority` matches exactly. The MGB
  halted-OAM-DMA render has the correct checkerboard but lacks the expected
  18-pixel sprite, comparing by shade.
- **Acid2:** DMG and CGB frames captured after eight frames each match the
  upstream references with zero differing pixels.
- **Blargg:** DMG and CGB sound aggregates pass all 12 checks. CPU
  instructions, instruction timing, and both memory timing aggregates pass.
  In total, 55 selected ROMs pass via the serial or RAM result protocol.
  In the previous visual run, `halt_bug.gb` and CGB `interrupt_time.gb`
  displayed **Passed** on the LCD.
- **Blargg OAM corruption:** the aggregate passes all eight checks and
  seven standalone ROMs pass. Standalone `7-timing_effect` times out:
  its text output advances beyond cartridge RAM and overwrites its own
  working memory. The aggregate runs that check without overflowing.
- **MagenTests:** the CGB priority, HDMA, KEY0, LCD-off, and mapper ROMs were
  checked visually. The LCD-off and out-of-bounds SRAM ROMs were also checked
  on DMG.
- **rtc3test v004:** basic (8/8), range (7/7), and sub-second writes (8/8)
  passed on both DMG and CGB after selecting each screen with joypad input.
- **Generated mapper tests:** exercise MBC30, MMM01, M161, Wisdom Tree, MBC6,
  MBC7, HuC1, HuC3, Pocket Camera, and TAMA5 through cartridge bus reads
  and writes. See the [mapper status](../docs/MAPPER_IMPLEMENTATION_PLAN.md)
  for coverage and hardware validation gaps.
- **Mealybug:** exact RGB matches at the `LD B,B` breakpoint are **24/24
  DMG-blob** and **27/27 CGB-C** for tests with real expected images. The four
  other CGB-C PNGs (`m3_lcdc_win_en_change_multiple_wx` and
  `m3_wx_4_change`, `m3_wx_5_change`, `m3_wx_6_change`) say “Expected result
  not currently available.” Upstream has hardware photos for them, which
  support visual inspection but do not establish pixel-exact agreement.

## Link cable verification

Run `ctest --test-dir build -R steamgb_local_link_rom_tests --output-on-failure`
from a test-enabled build. Run `build/steamgb_local_link_rom_tests 20261229`
to repeat with a different reproducible seed.

The test generates an original ROM locally. Each emulated console starts at
a different randomized offset and uses its own DIV register to generate two
8-bit numbers. The ROM exchanges both bytes over the local link, echoes the
received bytes, and checks that both consoles finish. The host verifies the
received and echoed data and the bytes transmitted over the wire. Each run
uses 64 offsets per mode: DMG, standard CGB, fast CGB, and double-speed fast CGB.

A separate in-process simulation runs the same exchange under lockstep input
delivery, with asymmetric one-way delays up to 1,000/2,000 ms plus up to 500 ms
of jitter. It holds emulation until the required remote input arrives, including
when later packets arrive first. These are simulated latency tests; they
do not exercise sockets or establish Steam networking support.

The same test also runs two independent lockstep replicas over a test double
for Steam's reliable, ordered message mode. Each replica checks a session
hello (protocol, App ID, ROM identity, hardware mode, and launch parameters)
before accepting inputs. The transport delays messages that would overtake a
prior message and simulates loss followed by a retry. Both replicas must
consume the same ordered inputs and reproduce the direct cable's exact echo
result. Negative cases cover mismatched hellos, duplicate input, and late input
after disconnect. This verifies the simulation only; it does not load the
Steam SDK or use Steam's relay, matchmaking, or retransmission code.

### Recorded results

Five reproducible runs (default seed plus `20261229`, `3141592653`,
`2654435769`, and `4294967295`) passed **1,280 direct exchange-and-echo
trials**, **320 simulated latency sessions**, and **320 simulated
Steam-style transport sessions**. Across the direct trials, all 256 possible
byte values were transmitted. The highest-latency Steam-style case passed
**80/80 sessions** at 1,000/2,000 ms one-way delays plus up to 500 ms of
jitter and simulated loss. The slowest echo took 7.03 seconds of simulated
wall time. The full local CTest suite passed 22/22, and the link verification
test passed under UBSan.
