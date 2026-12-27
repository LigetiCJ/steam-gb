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
  does not yet select hardware-model variants.
- `build/steamgb-serial-rom-runner path/to/test.gb [cycle-limit]` captures SB/SC
  text and Blargg's optional `$A000` status/signature. The serial device currently
  models a disconnected peer (incoming bits are high) or explicitly supplied
  external clock edges, not online/local link partners.
- The current build does not automatically run these ROMs. The optional
  Mooneye and serial runners recognize their respective result protocols. Tests
  requiring a serial link, a hardware model other than DMG, or model-specific
  boot behavior should not be counted as DMG failures without adapting their
  documented expectations.
- The Mooneye, serial, and frame-render runners reject header-marked CGB-only
  ROMs as `UNSUPPORTED`; they do not silently treat a DMG run as a CGB result.
- Mealybug tests specifically exercise mid-mode-3 effects. This PPU's initial
  scanline renderer models SCX and OBJ timing penalties but not the pixel FIFO,
  mid-line register effects, or window fetch penalty, so many Mealybug tests
  are expected to fail until dot/FIFO timing is implemented.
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
  interrupt `ie_push`, DMG ABC boot `boot_regs-dmgABC`,
  `boot_hwio-dmgABCmgb`, `boot_div-dmgABCmgb`,
  serial `boot_sclk_align-dmgABCmgb`, and `unused_hwio-GS`, timer
  `tima_reload/tima_write_reloading/tma_write_reloading/tim00/tim01/tim10/tim11`,
  MBC1 `bits_mode/bits_bank1/bits_bank2/bits_ramg`,
  MBC2 `bits_romb/bits_ramg/ram`, MBC5 `rom_512kb`, and PPU
  `hblank_ly_scx_timing-GS`, `intr_1_2_timing-GS`, `intr_2_0_timing`,
  `intr_2_mode0_timing`, `intr_2_mode3_timing`, `intr_2_oam_ok_timing`,
  `stat_lyc_onoff`, `vblank_stat_intr-GS`, and `stat_irq_blocking`.
  OAM DMA `basic/reg_read/start/timing/restart/sources-GS` and
  CALL/JP/RET/PUSH/RST interrupt/stack timing probes that overlap DMA also pass
  after bus arbitration fixes. In the full 12-ROM PPU acceptance group, 10 pass;
  the remaining PPU timing tests are listed below. The full 75-ROM acceptance
  tree is currently 64/75 on this DMG-ABC post-boot
  runner; nine failures are other boot-model variants.
- **Mooneye mapper ROMs:** all 28 emulator-only MBC1/MBC2/MBC5 ROMs pass,
  including MBC1 multicart banking.
- **Blargg pass:** the aggregate `cpu_instrs.gb`, all 11
  `cpu_instrs/individual` ROMs, `instr_timing/instr_timing.gb`,
  `mem_timing/mem_timing.gb`, and `mem_timing-2/mem_timing.gb` report success
  through serial output or Blargg's memory-result protocol.
- **Blargg HALT:** `halt_bug.gb` displays **Passed** on its LCD output. The
  serial/status runner reaches its terminal self-loop without a result marker,
  so this ROM must be judged from its screen output.
- **MagenTests DMG pass:** `ppu_disabled_state.gbc` and the MBC1/3/5
  out-of-bounds SRAM ROMs rendered the documented all-white DMG pass screen.
- **Blargg APU pass:** DMG sound singles `01`–`08` and `11` pass. The aggregate
  reports failures in tests `09`, `10`, and `12`.
- **Known failures / incomplete fidelity:** Mooneye's
  `intr_2_mode0_timing_sprites`, `lcdon_timing-GS`, and
  `lcdon_write_timing-GS` fail. Address-specific bus phases, STAT read windows,
  and the OAM scan lock edge pass HBlank/SCX and non-sprite mode-0/mode-3
  probes; the remaining sprite interrupt and LCD-on timing still need finer
  PPU edge/strobe modeling. Blargg `oam_bug.gb` awaits final DMG OAM corruption
  validation. Blargg active-wave-RAM cases `09`, `10`, and `12` still fail
  because channel-3 latch and CPU access strobes are not yet synchronized.
  Both Mooneye TIMA/TMA reload-write tests and Blargg `instr_timing.gb` pass.
- **Unverified / unsupported:** `interrupt_time.gb` requires CGB speed
  switching and is not a DMG test.
  Mealybug image comparisons, Blargg CGB sound, MagenTests' CGB
  PPU/HDMA/KEY0 cases, and CGB Acid2 have not been validly run; they require
  native CGB emulation and a model-aware runner.

The optional runner is built with `-DSTEAMGB_BUILD_ROM_TEST_RUNNER=ON`.
`steamgb-mooneye-runner <test.gb>` recognizes the Mooneye breakpoint/register
protocol. `steamgb-render-rom-frame <test.gb> <frames> <output.ppm>` produces
frames for visual comparison.
