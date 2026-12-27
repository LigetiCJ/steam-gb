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
  `LD B,B` breakpoint and Fibonacci pass/fail register signatures. The runner
  does not yet implement serial output or hardware-model selection.
- The current build does not automatically run these ROMs or interpret their
  pass/fail reporting protocol outside the optional Mooneye runner. Tests
  requiring a serial link, a hardware model
  other than DMG, or model-specific boot behavior should not be counted as DMG
  failures without adapting their documented expectations.
- Mealybug tests specifically exercise mid-mode-3 effects. This PPU's initial
  scanline renderer uses a fixed mode-3 duration, so many Mealybug tests are
  expected to fail until dot/FIFO timing is implemented.
- `dmg-acid2` is a useful visual test, but no screenshot comparison is wired
  into CTest yet.
- CGB tests are for future CGB support; the current emulator is DMG-first.
- Preserve applicable upstream notices if test material is ever redistributed.
  The no-license Blargg/MBC3 tester assets must not be redistributed without
  permission. All test assets must remain separate from product ROMs and
  customer content.

## Verification snapshot (2026-12-27)

Results below are from the current DMG implementation and the downloaded
Mooneye build `mts-20260714-0944-31510e1`. They are a targeted sample, not a
claim of full compatibility.

- **DMG Acid2 v1.0:** rendered frame compared against `reference-dmg.png`;
  0 of 23,040 pixels differed.
- **Mooneye pass:** `daa`, `ei_sequence`, `halt_ime0_ei`, `if_ie_registers`,
  interrupt `ie_push`, DMG boot `boot_regs/boot_hwio/boot_div`, timer
  `tim00/tim01/tim10/tim11`, MBC1 `bits_mode/bits_bank1/bits_bank2/bits_ramg`,
  MBC2 `bits_romb/bits_ramg/ram`, MBC5 `rom_512kb`, PPU `stat_lyc_onoff`,
  `vblank_stat_intr-GS`, `stat_irq_blocking`, and mode-0/mode-3 interrupt
  tests. OAM DMA `basic/reg_read/start/timing/restart/sources-GS` and
  CALL/JP/RET/PUSH/RST interrupt/stack timing probes that overlap DMA also pass
  after bus arbitration fixes. In the latest 17-ROM targeted sample, 14 passed;
  the other three were the LCD-on/HBlank timing cases below.
- **Known failures / incomplete fidelity:** PPU LCD-on timing and HBlank/SCX
  tests fail because startup/raster timing is simplified.
- **Not yet run:** Blargg's interactive/display-based suites, Mealybug image
  comparisons, MagenTests, and CGB Acid2. The CGB tests are expected to fail
  until native CGB behavior is implemented.

The optional runner is built with `-DSTEAMGB_BUILD_ROM_TEST_RUNNER=ON`.
`steamgb-mooneye-runner <test.gb>` recognizes the Mooneye breakpoint/register
protocol. `steamgb-render-rom-frame <test.gb> <frames> <output.ppm>` produces
frames for visual comparison.
