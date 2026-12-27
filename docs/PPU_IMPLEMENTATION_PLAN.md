# PPU implementation plan

This plan describes how to add video emulation without changing the current
CPU instruction interface. It is a proposal, not a record of implemented or
measured behavior. No project-side hardware measurements were made for this
plan; timing values below are Pan Docs documented values, not local
measurements. Hardware facts below are identified as **documented**;
choices explicitly called **initial simplifications** are implementation
tradeoffs to revisit against test ROMs and hardware.

## Scope and delivery phases

Implement in separable increments so a useful DMG renderer does not depend on
CGB support:

1. **Bus/timing groundwork.** Introduce a PPU/video component and a single
   master-clock convention. Route LCD register and video-memory accesses
   through it; keep timer and existing interrupt behavior intact. Add small
   tests for memory ownership, mode transitions, and frame-boundary timing.
2. **DMG timing and status.** Implement LCD enable/disable, LY/LYC, modes 0–3,
   the STAT interrupt line, VBlank interrupt, VRAM/OAM access gates, and
   baseline OAM DMA arbitration. Begin with exact line/frame timing and a
   fixed mode-3 baseline; then add SCX/window/object penalties as a distinct
   accuracy increment.
3. **DMG pixels.** Render BG, window, and sprites to a deterministic 160×144
   framebuffer, with DMG palettes, priority, flips, 8×16 sprites, and the
   ten-objects-per-line selection limit. Test rendered pixels separately
   from raster timing.
4. **CGB compatibility mode.** Keep DMG-style displayed graphics while
   modeling differences of CGB hardware running in compatibility mode only
   where tests/reference behavior require them. Do not assume compatibility
   mode is identical to a physical DMG (for example, the DMG STAT-write
   glitch is absent on CGB in compatibility mode).
5. **Native CGB rendering and memory.** Add banked VRAM and map attributes,
   BG/OBJ palette RAM, CGB priority and object-order rules, then support
   double-speed CPU operation while keeping PPU dots at the LCD's normal
   rate. CGB HDMA is a later DMA feature, not a prerequisite for the first
   CGB frame.

**Initial simplifications:** defer mid-scanline register-write effects,
   revision-specific quirks, OAM corruption, LCD startup edge cases, STAT
   write glitches, line-153's early LY reset, and CGB HDMA until a test requires
   them. Document each such gap rather than presenting it as hardware-accurate.

## Timing, modes, interrupts, and access

### Documented timing model

- A frame is 154 lines × 456 dots = 70,224 dots: visible LY 0–143 and VBlank
  LY 144–153. VBlank is 4,560 dots; nominal rate is about 59.7 Hz.
- Visible-line sequence is mode 2 (OAM search, 80 dots), mode 3 (pixel
  transfer, 172–289 dots), then mode 0 (HBlank, remainder of the fixed
  456-dot line: 87–204 dots). Mode 3 varies; its baseline includes 160 output
  pixels plus 12 setup dots. Fine SCX scrolling, a visible window, and
  objects extend mode 3 and shorten mode 0.
- Mode 1 covers the ten VBlank lines. Entering mode 1 at LY 144 requests the
  VBlank interrupt (IF bit 0). STAT mode bits are 0=HBlank, 1=VBlank,
  2=OAM, 3=transfer; with LCD disabled, STAT reports mode 0.
- The STAT interrupt sources (enabled mode 0/1/2 and LY=LYC) are ORed into
  one line; IF bit 1 is requested on a low-to-high edge, not independently
  for every active source. LY=LYC is continuously compared and the STAT
  coincidence flag is read-only.
- On DMG, CPU VRAM access is blocked during mode 3; OAM and the FExx range are
  blocked during modes 2 and 3. A blocked write does not modify memory; a
  blocked read is undefined (typically FF). LCD-off operation gives full
  video-memory access. On CGB, palette data ports are also blocked in mode 3;
  CGB palette index registers are not.

The fixed-line schedule is the correct first milestone. A fixed 172-dot
mode 3 is **not** sufficient for timing-sensitive software: implement SCX
fine-scroll and window/object penalties before claiming variable mode-3
accuracy. Pan Docs documents a 6-dot window penalty and a 6–11-dot OBJ
penalty algorithm; there are detailed interactions and exceptions beyond
those summary values.

### Initial status/interrupt behavior

Keep one authoritative PPU mode/LY state and derive STAT's mode and
coincidence bits when read. Store STAT's four interrupt-enable bits and LYC
as PPU registers. Recompute the combined STAT interrupt line whenever a
source or its enable changes, and request `MemoryBus::Interrupt::lcd_stat`
only on a low-to-high transition. Request `MemoryBus::Interrupt::vblank` on
entry to LY 144 / mode 1. These are requests in IF; CPU service remains
governed by IE and IME.

Initial LCD-off policy should set mode 0 and grant access; settling the exact
LY reset/STAT coincidence behavior on LCD disable and re-enable is a testable
follow-up, not an assumed detail. In particular, defer the documented DMG
spurious STAT interrupt on writes to STAT. Also defer LY becoming 0 a few
dots into line 153, but add a regression test when that quirk is implemented.
Do not collapse all STAT sources into separate interrupts; that misses STAT
blocking.

## Rendering behavior

### DMG pipeline

- Render tile pixels from VRAM's 2bpp format: two bytes per row, bit 7 leftmost,
  one 8×8 tile per 16 bytes. The two 32×32 tile maps at 9800–9BFF and
  9C00–9FFF select tiles. LCDC selects the BG/window map and either unsigned
  8000 tile addressing or signed 8800 addressing; objects always use
  unsigned 8000 addressing.
- BG uses SCX/SCY as a wrapping viewport into the 256×256 map. The window is
  not scrolled by SCX/SCY; its origin is `(WX - 7, WY)`, subject to LCDC and
  visibility conditions. Track the window's internal row counter: it advances
  only on scanlines on which the window is actually rendered.
- BGP maps BG/window color IDs to four DMG shades. OBP0/OBP1 do the same for
  objects, except object color ID 0 is transparent. On DMG, a nonzero BG
  pixel marked “behind BG” hides the object; BG color ID 0 does not.
- OAM has 40 four-byte entries. Mode-2 selection considers entries in OAM
  order and selects at most ten vertically overlapping objects per line;
  off-screen X does not exempt an object from that limit. Objects are 8×8
  or 8×16; in 8×16 mode the tile index's low bit is ignored. Apply X/Y flips
  and the selected DMG object palette. For overlapping nontransparent object
  pixels, DMG priority is lower X first, then lower OAM index.

Do not start with a full cycle-by-cycle FIFO implementation. A scanline
renderer can produce deterministic first images, but is an explicit
simplification: it will not reproduce writes that affect a line partway
through rendering, exact mode-3 stalls, or every priority/fetch race. Preserve
register values over time and render at mode-3 progress (or move to a FIFO
pipeline) before promising raster-effect accuracy.

### CGB extension

Native CGB mode needs two 8 KiB VRAM banks: bank 0 has tile/map bytes and bank
1 has corresponding map attributes. Attributes select tile bank, palette,
X/Y flips, and BG priority. Add eight BG and eight OBJ palettes in RGB555,
selected by BG/OBJ attribute fields; BG/OBJ priority resolution considers
LCDC.0, BG map priority, OAM priority, and BG color ID. CGB object ordering
defaults to OAM order, unlike DMG's X-then-OAM ordering; implement the OPRI
selection according to the intended model before claiming all CGB variants.
Keep compatibility-mode behavior separate from native CGB rendering.

## DMA interactions

FF46 starts OAM DMA from `XX00–XX9F` (`XX` 00–DF) to `FE00–FE9F`.
Pan Docs gives 160 M-cycles: 640 dots at normal speed and 320 dots at CGB
double speed. During DMG DMA the CPU is restricted to HRAM; model blocked
CPU accesses consistently, and transfer bytes must be copied by the DMA
engine rather than by CPU writes. The PPU also cannot read OAM normally while
DMA is active: during mode 2 selected objects are generally hidden, while
mode-3 fetches can see the DMA's in-flight OAM word. These are separate
effects from CPU OAM locking.

Start with deterministic sequential byte transfer and HRAM-only CPU access,
then test start/restart timing and mode overlap. Exact start offset, bus
conflicts, and the in-flight word behavior are fidelity work. CGB's distinct
cartridge/WRAM buses make CPU access during OAM DMA source-dependent, so do
not reuse the DMG global-lock rule for native CGB. Add CGB VRAM DMA (HDMA)
after banked VRAM and CGB timing exist.

## Register ownership and integration API proposal

### Current project API and remaining timing gaps

- `CpuBus` in `include/steamgb/cpu.hpp` retains `read8(address)`,
  `write8(address, value)`, and `tick(t_cycles)` for direct callers and simple
  test buses; default CPU-cycle hooks preserve their legacy access-before-tick
  behavior. `MemoryBus` overrides the cycle hooks with address-specific access
  phases while advancing the PPU one dot per T-cycle. There is no CGB
  speed-mode contract or half-T-cycle device clock.
- Bus sample phases are address-domain specific. The
  [DMG timing specification's PPU-register read analysis](https://ajoneil.github.io/dmg-timing-spec/registers/reads.html)
  places FF40–FF4B CPU capture at the end of T4 (`data_phase`); its
  [write analysis](https://ajoneil.github.io/dmg-timing-spec/registers/writes.html)
  describes the PPU-register write strobe across T3–T4. Separate
  [DMG-CPU B logic-analyzer measurements](https://iceboy.a-singer.de/doc/mem_patterns.html)
  place external-bus read sampling at T3R and writes from T2R through T4F.
  The current bus models external reads at T3R, PPU-register reads at the end
  of T4, and PPU/video writes at T4F; external-bus writes and the detailed
  within-strobe PPU write window remain incomplete. A single generic read/write
  phase cannot accurately model all of these paths.
- `MemoryBus` owns a `Ppu`, `Apu`, DMG serial port, timer, OAM-DMA state, WRAM,
  HRAM, IF, and IE. `Ppu` owns the single 8 KiB VRAM bank and OAM; CPU video
  accesses are gated by PPU mode. The current bus and video implementation are
  DMG-only: there is no banked WRAM/VRAM, CGB palette/attribute path, or HDMA.
- FF40–FF45 and FF47–FF4B are delegated to the PPU, FF46 starts bus-managed
  OAM DMA, FF10–FF3F are delegated to the APU, and FF01–FF02 are delegated to
  the serial port. IF/IE and timer state remain bus-owned.
- The CPU-to-PPU connection is address-phase-aware but not a complete
  per-half-cycle interconnect. STAT mode reads need the documented
  pre-transition bus-settling windows, and OAM writes can straddle the narrow
  Mode 2→3 permit gap. The remaining Mooneye LCD-on/STAT-edge cases are
  regression targets for those modeled windows, not reasons to add guessed
  dot offsets.

### Current ownership and follow-up

The core follows the proposed ownership boundary: `MemoryBus` owns `Ppu` and
decodes CPU-visible addresses, while `Ppu` owns its DMG VRAM, OAM, LCD
registers, and frame buffers. The existing API in
`include/steamgb/ppu.hpp` includes register access, CPU VRAM/OAM access gates,
DMA OAM writes, per-T-cycle `tick()`, and completed-frame access. `MemoryBus`
routes PPU interrupt requests into its IF register and coordinates FF46 OAM DMA.

The boundary should remain narrow as timing accuracy improves:

```cpp
class Ppu {
public:
    std::uint8_t read_register(std::uint16_t address) const noexcept;
    std::uint8_t write_register(std::uint16_t address, std::uint8_t value) noexcept;
    std::uint8_t cpu_read_vram(std::uint16_t address) const noexcept;
    void cpu_write_vram(std::uint16_t address, std::uint8_t value) noexcept;
    std::uint8_t cpu_read_oam(std::uint16_t address) const noexcept;
    void cpu_write_oam(std::uint16_t address, std::uint8_t value) noexcept;
    std::uint8_t tick(std::uint32_t t_cycles) noexcept;
};
```

`write_register()` and `tick()` return IF request bits; the bus passes those to
`MemoryBus::request_interrupt()`. Keep OAM-DMA privileged writes inside the
PPU boundary. For exact CPU/PPU races, replace or refine the coarse four-T-cycle
CPU bus access phase with shared sub-M-cycle events rather than exposing OAM or
VRAM arrays to the CPU. Native CGB support will need bank-aware PPU accessors
and palette-port mode-3 locks while preserving this ownership split.

## Frame output contract and determinism

Expose the last **completed** frame as an immutable snapshot of exactly
160×144 row-major pixels, indexed `y * 160 + x`. Define the pixel format
explicitly at the API boundary; recommended contract is four bytes per pixel
in RGBA8 order, with alpha 255, DMG shades converted through a fixed documented
four-entry palette, and CGB RGB555 expanded by a specified deterministic
conversion. Host SDL surfaces/renderers may convert this buffer, but must not
own emulated timing or mutate the PPU's working frame.

Publish once per emulated frame at the LY 144 / VBlank boundary, preserving a
stable copy until the next publication. LCD-disabled/first-frame output must
be defined as blank; Pan Docs documents a blank first frame after LCD
re-enable. Keep emulated frame sequence and all pixel conversion free of
wall-clock reads, random values, host refresh rate, and asynchronous rendering
state. This allows the same ROM/input sequence to produce the same frames.

The initial scanline renderer may write a full line at once. That satisfies
the buffer contract but is **not** hardware-exact for mid-line register
changes; a dot/FIFO renderer is needed for those raster effects.

## Validation and public test suites

Add project-owned unit tests first: mode sequence and 456-dot line/70,224-dot
frame lengths; mode-3 length and mode-0 remainder; STAT edge/STAT blocking;
LYC writes; VBlank IF at LY 144; blocked and permitted CPU VRAM/OAM accesses;
LCDC disable/re-enable; tile bitplane decoding; scroll wrap; window origin and
line counter; sprite limit, transparency, flips, and priority; FF46 copy and
CPU restrictions; and deterministic frame snapshots.

Then use public suites with model-aware expectations:

- [Mooneye Test Suite](https://github.com/Gekkio/mooneye-test-suite) has
  acceptance PPU tests for `hblank_ly_scx_timing-GS`,
  `intr_1_2_timing-GS`, `intr_2_0_timing`, `intr_2_mode0_timing`,
  `intr_2_mode3_timing`, `intr_2_oam_ok_timing`,
  `intr_2_mode0_timing_sprites`, `lcdon_timing-GS`,
  `lcdon_write_timing-GS`, `stat_irq_blocking`, `stat_lyc_onoff`, and
  `vblank_stat_intr-GS`; its suite also has OAM DMA tests. GS and model/revision
  suffixes are meaningful. The upstream README reports differing hardware
  results for some cases, so record expected models rather than treating every
  failure as an emulator defect.
- [Blargg's `gb-test-roms`](https://github.com/retrio/gb-test-roms) includes
  instruction/memory timing, interrupt timing, and OAM bug coverage useful
  for bus integration. It is not a substitute for image-based PPU tests.
- Add visual tests such as
  [dmg-acid2](https://github.com/mattcurrie/dmg-acid2) and the
  [Mealybug Tearoom Tests](https://github.com/mattcurrie/mealybug-tearoom-tests)
  for rendering/raster behavior; compare screenshots against their provided
  expected output and model.
- Pan Docs points to [MagenTests](https://github.com/alloncm/MagenTests) for
  CGB BG/OBJ priority behavior.

**Licensing caveat:** the current Mooneye Test Suite repository identifies its
license as MIT; preserve its notice if redistributing test materials. The
older `mooneye-gb` emulator repository is GPL-3.0+, a separate project: do not
copy its emulator code under the assumption that test ROMs share that
license. `gb-test-roms`, dmg-acid2, Mealybug, and other test-ROM repositories
may have per-ROM/material terms; verify the exact upstream license and
redistribution conditions before committing binaries, expected images, or
copied code. The downloaded Pan Docs chapters in `docs/reference/pandocs/`
are CC0 (see their local `LICENSE`); cite the source, but no source text needs
to be copied into the implementation.

## References

### Local downloaded references

- [`docs/REFERENCES.md`](REFERENCES.md) — project reference inventory and
  existing caveat to review ROM redistribution terms.
- [`docs/reference/pandocs/STAT.md`](reference/pandocs/STAT.md) — LY/LYC,
  STAT fields, line 153, and DMG STAT-write quirk.
- [`docs/reference/pandocs/LCDC.md`](reference/pandocs/LCDC.md) — LCDC bits,
  LCD-off behavior, and DMG/CGB LCDC.0 meaning.
- [`docs/reference/pandocs/Tile_Data.md`](reference/pandocs/Tile_Data.md) and
  [`docs/reference/pandocs/Tile_Maps.md`](reference/pandocs/Tile_Maps.md) —
  tile encoding, maps, scrolling, window, and CGB attributes/priority.
- [`docs/reference/pandocs/OAM_DMA_Transfer.md`](reference/pandocs/OAM_DMA_Transfer.md),
  [`docs/reference/pandocs/CGB_Registers.md`](reference/pandocs/CGB_Registers.md),
  [`docs/reference/pandocs/Memory_Map.md`](reference/pandocs/Memory_Map.md),
  and [`docs/reference/pandocs/Interrupts.md`](reference/pandocs/Interrupts.md).
- [`docs/reference/pandocs/LICENSE`](reference/pandocs/LICENSE) — CC0 1.0.

### Upstream Pan Docs

- [Rendering and PPU modes](https://gbdev.io/pandocs/Rendering.html)
- [Accessing VRAM and OAM](https://gbdev.io/pandocs/Accessing_VRAM_and_OAM.html)
- [STAT and LY](https://gbdev.io/pandocs/STAT.html)
- [Window behavior](https://gbdev.io/pandocs/Window.html)
- [Tile maps and CGB attributes](https://gbdev.io/pandocs/Tile_Maps.html)
- [OAM and sprite priority](https://gbdev.io/pandocs/OAM.html)
- [Palettes](https://gbdev.io/pandocs/Palettes.html)
- [OAM DMA](https://gbdev.io/pandocs/OAM_DMA_Transfer.html)
- [CGB registers](https://gbdev.io/pandocs/CGB_Registers.html)
- [Interrupt sources](https://gbdev.io/pandocs/Interrupt_Sources.html)
