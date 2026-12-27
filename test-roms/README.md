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
- **rtc3test v004** — `assets/rtc3test/rtc3test.gb` and its symbol file. The
  upstream repository is Unlicense.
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
- Select `--model cgb` to run CGB-only ROMs. Use
  `steamgb-render-rom-frame <rom> breakpoint <output.ppm>` for screenshot
  tests that signal completion with `LD B,B`.
- Mealybug tests specifically exercise mid-mode-3 effects. The DMG PPU samples
  background map and bitplane reads at their fetch stages and monochrome
  palettes at pixel output. Window and sprite composition still use a scanline
  snapshot, so some mid-line effects remain incomplete.
- `dmg-acid2` is a useful visual test, but no screenshot comparison is wired
  into CTest yet.
- Preserve applicable upstream notices if test material is ever redistributed.
  The no-license Blargg/MBC3 tester assets must not be redistributed without
  permission. All test assets must remain separate from product ROMs and
  customer content.

## Verification snapshot (2026-12-27)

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
  `halt_bug.gb` and CGB `interrupt_time.gb` display **Passed** on the LCD.
- **Blargg OAM corruption:** the aggregate passes all eight checks and
  seven standalone ROMs pass. Standalone `7-timing_effect` times out:
  its text output advances beyond cartridge RAM and overwrites its own
  working memory. The aggregate runs that check without overflowing.
- **MagenTests:** the CGB priority, HDMA, KEY0, LCD-off, and mapper ROMs were
  checked visually. The LCD-off and out-of-bounds SRAM ROMs were also checked
  on DMG.
- **rtc3test v004:** basic (8/8), range (7/7), and sub-second writes (8/8)
  passed on both DMG and CGB after selecting each screen with joypad input.
- **Remaining raster differences:** at the Mealybug `LD B,B` breakpoint,
  18/24 DMG-blob and 1/31 CGB-C reference images match exactly. Live
  background fetches make `m3_lcdc_bg_map_change`, `m3_scx_high_5_bits`,
  `m3_scy_change`, and `m3_lcdc_tile_sel_change` exact. DMG
  `m3_lcdc_bg_en_change` still differs by four pixels. CGB compatibility
  mode uses the live background fetch stages as well; the CGB-C
  `m3_scx_high_5_bits` reference is down to 19 differing pixels.
  Sampling the live sprite-output gate brings DMG `m3_lcdc_obj_en_change`
  to two differing pixels and its variant to 98.
  The DMG window fetcher makes all 11 window references exact. CGB compatibility
  mode's live window fetches bring `m3_lcdc_win_en_change_multiple` from
  8,982 to 287 differing pixels.
