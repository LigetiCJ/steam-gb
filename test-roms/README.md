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
  `LD B,B` breakpoint and Fibonacci pass/fail register signatures. Pass
  `--model cgb` when the ROM expects the native CGB model.
- `build/steamgb-serial-rom-runner path/to/test.gb [cycle-limit]` captures SB/SC
  text and Blargg's optional `$A000` status/signature. The serial device currently
  models a disconnected peer (incoming bits are high) or explicitly supplied
  external clock edges, not online/local link partners.
- The current build does not automatically run these ROMs. Development runners
  accept `--model dmg|cgb`; the default remains `dmg`. For example,
  `build/steamgb-render-rom-frame assets/cgb-acid2/cgb-acid2.gbc 3 frame.ppm --model cgb`
  renders a CGB frame. Render at least three frames for Acid2 and
  MagenTests so the ROM's setup/initial handoff frames are not mistaken for
  the finished diagnostic image.
- Header-marked CGB-only ROMs are rejected when the selected model is DMG;
  they are never silently counted as CGB results.
- Mealybug tests specifically exercise mid-mode-3 effects. This PPU's initial
  scanline renderer models SCX and OBJ timing penalties but not the pixel FIFO,
  mid-line register effects, or window fetch penalty, so many Mealybug tests
  are expected to fail until dot/FIFO timing is implemented.
- `dmg-acid2` is a useful visual test, but no screenshot comparison is wired
  into CTest yet.
- The first native CGB PPU milestone supports VBK-banked VRAM/map attributes,
  BG/OBJ palette RAM and RGB555 output, CGB BG/OBJ priority, and OAM-index
  priority (plus the writable OPRI selector). Follow-up work now models the
  documented native-CGB and CGB compatibility-mode CPU/IO handoff values,
  KEY0's post-boot lock, HDMA, WRAM banking, and double-speed CPU/timer
  operation, and the initial revision-aware CGB APU behavior. It still does
  not execute a CGB boot ROM; CGB serial fast mode and remaining CGB audio
  differences are incomplete.
- Preserve applicable upstream notices if test material is ever redistributed.
  The no-license Blargg/MBC3 tester assets must not be redistributed without
  permission. All test assets must remain separate from product ROMs and
  customer content.

## Verification snapshot (2026-12-27)

Results below are from the current DMG implementation and the downloaded
Mooneye build `mts-20260714-0944-31510e1`. They are a targeted sample, not a
claim of full compatibility.

- **DMG Acid2 v1.0:** rendered frame compared against `reference-dmg.png`;
  0 of 23,040 pixels differed (render the third frame to skip the initial
  setup frame).
- **Mooneye pass:** `daa`, `ei_sequence`, `halt_ime0_ei`, `if_ie_registers`,
  interrupt `ie_push`, DMG ABC boot `boot_regs-dmgABC`,
  `boot_hwio-dmgABCmgb`, `boot_div-dmgABCmgb`,
  serial `boot_sclk_align-dmgABCmgb`, and `unused_hwio-GS`, timer
  `tima_reload/tima_write_reloading/tma_write_reloading/tim00/tim01/tim10/tim11`,
  MBC1 `bits_mode/bits_bank1/bits_bank2/bits_ramg`,
  MBC2 `bits_romb/bits_ramg/ram`, MBC5 `rom_512kb`, PPU `stat_lyc_onoff`,
  `vblank_stat_intr-GS`, `stat_irq_blocking`, and the mode-0/mode-3 interrupt
  tests. OAM DMA `basic/reg_read/start/timing/restart/sources-GS` and
  CALL/JP/RET/PUSH/RST interrupt/stack timing probes that overlap DMA also pass
  after bus arbitration fixes. In the full 12-ROM PPU acceptance group, 8 pass;
  the remaining LCD-on/HBlank/SCX and sprite-interrupt timing tests are listed
  below. The full 75-ROM acceptance tree is 62/75 on this DMG-ABC post-boot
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
- **Blargg CGB APU pass:** all twelve `cgb_sound/rom_singles` tests pass with
  `--model cgb`.
- **Known failures / incomplete fidelity:** rerunning all 75 Mooneye acceptance
  ROMs gives the same 62 passes and 13 failures shown above: nine tests target
  other boot-model variants, and four exercise the known LCD-on/HBlank/sprite
  interrupt timing gaps. Mooneye's
  `lcdon_timing-GS`, `lcdon_write_timing-GS`, `hblank_ly_scx_timing-GS`, and
  `intr_2_mode0_timing_sprites` fail. LCD-on and HBlank edges need tighter
  CPU/PPU access-phase scheduling; sprite mode-3 fetch penalties are modeled
  but the interrupt-timing ROM still fails. Blargg `oam_bug.gb` fails because
  DMG OAM corruption is not implemented. Blargg DMG-sound cases `09`, `10`,
  and `12` still fail because bus samples
  cannot yet align to channel-3's exact fetch T-cycle. Both Mooneye TIMA/TMA
  reload-write tests and Blargg `instr_timing.gb` now pass.
- **Unverified / unsupported:** `interrupt_time.gb` requires CGB speed
  switching and is not a DMG test. Mealybug image comparisons and MagenTests'
  HDMA case remain unsupported.

## Native CGB PPU milestone (2026-12-27)

- **CGB-acid2 v1.1:** rendered with `--model cgb`; the third-frame image shows
  the expected colored face and title. This is a visual check, not an automated
  reference-image pixel comparison.
- **MagenTests `bg_oam_priority.gbc`:** the third-frame output shows the
  expected five solid-green and three green/blue split objects, with no red
  priority errors.
- **MagenTests `oam_internal_priority.gbc`:** the third-frame output shows the
  two expected OAM-priority pairs. Both are visual checks against the test's
  included expected descriptions/images, not pass-marker protocols.
- CGB core unit tests cover VBK separation, BG palette index/data behavior,
  map-attribute tile-bank/palette selection, RGB555 conversion, and isolation
  of CGB registers from the DMG model.
- **Mooneye CGB compatibility handoff:** `boot_regs-cgb`, `boot_hwio-C`, and
  `bits/unused_hwio-C` pass with `--model cgb`. The runner selects native CGB
  versus compatibility-mode CPU/IO handoff based on the cartridge CGB flag.
- **Mooneye CGB divider handoff:** `boot_div-cgbABCDE` passes with the default
  CGB revision; `boot_div-cgb0` passes with
  `--model cgb --cgb-revision cgb0`. The upstream
  [`ABCDE`](https://github.com/Gekkio/mooneye-test-suite/blob/main/misc/boot_div-cgbABCDE.s)
  and [`CGB0`](https://github.com/Gekkio/mooneye-test-suite/blob/main/misc/boot_div-cgb0.s)
  tests specify six divider samples: ABCDE expects
  `$27,$28,$28,$29,$2A,$2C` after 27 NOPs, while CGB0 expects
  `$29,$2A,$2A,$2B,$2C,$2E` after 24 NOPs. Counting the instruction
  entry path to the bus read (which samples before advancing that M-cycle)
  yields raw internal phases `$2678` and `$2884`, respectively. These
  test-ROM/header-specific handoffs do not emulate the complete boot sequence;
  the DIV phase for arbitrary CGB cartridge headers and compatibility-mode
  player input remains boot-duration-dependent.
- **MagenTests `key0_lock_after_boot.gbc`:** the third-frame render is uniformly
  green (23,040 pixels), confirming that the post-boot KEY0 write is locked out.
- **CGB APU reset:** MemoryBus selects the CGB hardware mode and seeds the
  revision/compatibility-specific post-boot APU state; the CGB sound single ROMs
  pass.
The optional runner is built with `-DSTEAMGB_BUILD_ROM_TEST_RUNNER=ON`.
`steamgb-mooneye-runner <test.gb>` recognizes the Mooneye breakpoint/register
protocol. `steamgb-render-rom-frame <test.gb> <frames> <output.ppm>` produces
frames for visual comparison. The Mooneye runner defaults to CGB revision
ABCDE; select `--cgb-revision cgb0` with `--model cgb` for the original CGB0
hardware profile.
