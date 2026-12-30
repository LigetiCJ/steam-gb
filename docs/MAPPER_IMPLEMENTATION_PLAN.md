# GB/GBC cartridge mapper implementation plan

The [design target](../DESIGN.md#cartridge-mapper-coverage) covers the documented
cartridge families. The inventory below is the hardware contract; this table
records what the runtime implements and what remains open.

| Family | Implemented and exercised | Remaining limits |
| --- | --- | --- |
| ROM, ROM+RAM, MBC1/MBC1M, MBC2, MBC3, MBC5 | Normal bank/RAM behavior, battery persistence, MBC3 latch and real-time catch-up, MBC5 rumble. Mooneye mapper tests cover MBC1/2/5; `rtc3test` covers MBC3. | ROM+RAM wiring remains a compatibility profile. |
| MBC30, MMM01, M161, Wisdom Tree | Expanded RTC/SRAM banking; MMM01 menu and mask/lock behavior; single-latch M161 and address-latch Wisdom Tree. Generated-ROM tests cover these paths. | M161/Wisdom Tree require an explicit mapper selection. MBC30 needs one if standard capacity fields do not distinguish the board; MMM01's undocumented unmapped-mode behavior is not verified. |
| MBC6 | Split ROM/flash and SRAM windows; flash ID, erase, page program, protection, busy polling, and persistent flash. Generated-ROM tests cover split banking, programming, erase, and reload. | Busy durations are modeled; no real cartridge or Mobile Adapter validation. |
| MBC7 | Latched tilt, rumble, clocked EEPROM, and battery reload. Generated-ROM tests cover sensor latching, gating, read/write commands and busy polling. | Real sensor calibration, signal edges, and EEPROM timings need hardware comparison. |
| HuC1, HuC3 | RAM/ROM banking and injectable IR; HuC3 nibble mailbox, minute/day RTC, event-time adjustment, and battery reload. | HuC3 commands complete immediately. MCU timing, speaker output, alarm signaling, and undocumented commands are open. |
| Pocket Camera | Register and SRAM banking, exposure-based busy timing, pause/resume, 4×4 threshold matrix, 2bpp tile output, injectable luminance frame, and SRAM persistence. | Uses fixed neutral input unless a caller supplies a frame. Analog sensor processing, incremental readout writes, PHI write arbitration, and webcam UI are open. |
| TAMA5 | Unlock, banking, 32-byte storage, known clock commands and page access, calendar progression, and battery reload. | Buzzer, alarm signaling, undocumented MCU commands, and invalid-BCD rollover are open. |
| MBC4, EMS, Bung, Sachen, Sintax, Vast Fame | No board emulation. | Board-specific behavior or identification needs stronger evidence and hardware fixtures. |

New peripheral and multicart paths were exercised with generated fixtures;
those results do not establish compatibility with all released cartridges.

## Evidence labels and scope

- **Documented**: behavior described by Pan Docs or a technical reference, but
  still requires implementation and tests.
- **Reported / needs verification**: reverse-engineering notes, forum reports,
  heuristics, or behavior explicitly marked uncertain by its source. Preserve
  this distinction in code comments and compatibility reports.
- **Research-only**: enough is known to identify a family or cartridge, but not
  enough to responsibly implement its hardware behavior.

Pan Docs describes the official header type at `$0147` as a hardware hint, not
as a complete hardware fingerprint. Headerless/modified multicart images,
misdumped ROMs, and unlicensed mapper IDs need secondary identification and
user override support. Do not silently treat an unknown or ambiguous type as
ROM-only.

## Mapper inventory

The bank sizes below describe common/documented silicon wiring. Physical ROM
size, address-line masking, and out-of-range reads must be handled from the
loaded image and mapper wiring rather than by assuming every register value
names a populated bank.

| Family / variants | Header IDs and identification | Addressing behavior to implement | Persistent state / peripherals | Evidence and caveats |
| --- | --- | --- | --- | --- |
| **No-MBC**: ROM; ROM+RAM | `$00` ROM-only; `$08` ROM+RAM; `$09` ROM+RAM+battery | Direct 32 KiB ROM mapping. `$A000–BFFF` accesses the attached RAM directly when present; no bank registers. The `$08/$09` behavior is listed in the header table but no licensed cartridge is known to use it and its exact behavior is explicitly unknown. Keep it a selectable compatibility profile, not an unquestioned assumption. | Optional SRAM; battery-backed for `$09`. | ROM-only is documented. `$08/$09` uncertainty: [Pan Docs header](https://gbdev.io/pandocs/The_Cartridge_Header.html#0147--cartridge-type), [No-MBC overview](https://gbdev.io/pandocs/MBCs.html). |
| **MBC1**: standard, large-ROM wiring | `$01`, `$02` (+RAM), `$03` (+RAM+battery) | `$0000–3FFF` fixed bank except large-ROM wiring in mode 1; `$4000–7FFF` bank from low 5 bits plus upper 2 bits; zero low register remaps to one; `$4000–5FFF` chooses RAM bank or upper ROM bits; `$6000–7FFF` mode. RAM enable is low nibble `$A`. Large (≥1 MiB) boards wire upper bits into ROM banking and have fixed 8 KiB RAM rather than 32 KiB banked RAM. Apply cart-size masking after bank selection while preserving the full low-register zero-remap rule. | Optional 8 KiB or 4×8 KiB SRAM; battery for `$03`. | Register/mode behavior documented. Large-ROM wiring is board-specific but Pan Docs says all ≥1 MiB MBC1 carts use it. [Pan Docs MBC1](https://gbdev.io/pandocs/MBC1.html). |
| **MBC1M** multicart wiring | Usually still `$01–03`; infer from bank structure and/or bank `$10` containing a Nintendo header. Permit explicit database/user override. | MBC1-like, but low register's top bit is disconnected and upper register contributes to bank bits 4–5 (not 5–6). Mode 1 selects game roots at banks `$00/$10/$20/$30`; ordinary low-bank zero remap still examines the full low register. Model as a wiring variant, not a separate register protocol. | Same RAM possibilities as MBC1 board wiring; some carts are multicarts with multiple sub-ROMs. | Documented variant and heuristics; header alone cannot distinguish it. Bad dumps can duplicate banks. [Pan Docs MBC1, MBC1M section](https://gbdev.io/pandocs/MBC1.html#mbc1m-1-mib-multi-game-compilation-carts). |
| **MBC2** | `$05`; `$06` adds battery | `$0000–3FFF` writes decode by address bit A8: clear enables/disables RAM, set selects ROM bank. ROM is 16 banks (up to 256 KiB); selected bank 0 maps as 1. `$A000–A1FF` is 512 internal 4-bit cells, mirrored through `$BFFF`; only low nibble is stored/read reliably. | Internal 512×4-bit SRAM; persistent with `$06`. Store as 512 nibbles (or canonicalized bytes), not header-declared external RAM. | Documented; upper read nibble is unspecified, so make it a compatibility policy (commonly `$F` high nibble) rather than a guaranteed hardware fact. [Pan Docs MBC2](https://gbdev.io/pandocs/MBC2.html). |
| **MBC3**: RTC and non-RTC variants | `$0F` timer+battery; `$10` timer+RAM+battery; `$11` plain; `$12` RAM; `$13` RAM+battery | Fixed bank 0, switchable 7-bit ROM bank (`0` remaps to `1`); `$4000–5FFF` selects RAM bank `$00–07` or RTC register `$08–0C`; `$6000–7FFF` latches RTC on `$00` then `$01`; `$0000–1FFF` gates RAM/RTC access. | Optional 32 KiB SRAM; RTC registers seconds/minutes/hours/9-bit day plus halt and carry; battery-backed RTC on timer+battery types. Save live RTC state separately from latched read snapshot. | Documented. RTC timing, halt/carry, latch edge, persistence, and host-time policy need dedicated tests. [Pan Docs MBC3](https://gbdev.io/pandocs/MBC3.html). |
| **MBC30** expanded MBC3 | No unique `$0147` code: Japanese *Pocket Monsters: Crystal Version* uses MBC30 while related releases identify as MBC3. Resolve through ROM identity/database, capacity evidence, or user override. | MBC3-compatible register protocol with 8-bit ROM bank selection (4 MiB / 256 banks) and 8 RAM banks (64 KiB). RTC behavior is MBC3-like. | Up to 64 KiB SRAM plus RTC, battery-backed. | Pan Docs documents the 4 MiB/64 KiB expansion and single known release; normal header metadata may not distinguish it. [Pan Docs MBC3, MBC30](https://gbdev.io/pandocs/MBC3.html#mbc30). |
| **MBC5**: normal and rumble | `$19`, `$1A` (+RAM), `$1B` (+RAM+battery), `$1C` (rumble), `$1D` (rumble+RAM), `$1E` (rumble+RAM+battery) | Fixed bank 0; switchable 9-bit ROM bank, split `$2000–2FFF` low 8 and `$3000–3FFF` high bit; bank 0 is legal in upper window. `$4000–5FFF` selects RAM bank. RAM enable via low nibble `$A`. Supports up to 512 ROM banks / 16 RAM banks. On rumble boards bit 3 of RAM-bank register is motor control, leaving 8 RAM bank bits. | Optional SRAM (8/32/64/128 KiB according to board/header); battery per type; rumble output event/state. | Documented. Avoid conflating rumble bit with RAM bank 3. MBC5 is the only Nintendo MBC explicitly guaranteed for CGB double-speed. [Pan Docs MBC5](https://gbdev.io/pandocs/MBC5.html). |
| **MBC6** | `$20` | Two independent 8 KiB ROM/flash windows at `$4000–5FFF` and `$6000–7FFF`, each selecting one of 128 banks; two independent 4 KiB SRAM windows at `$A000–AFFF` and `$B000–BFFF`, each selecting one of 8 banks. Mapper controls RAM/flash enable, flash-vs-ROM selection, and flash write protection. Flash command sequences are bus writes through mapped windows, not a host-side save shortcut. | 1 MiB Macronix flash (with a hidden 256-byte region), SRAM, nonvolatile sector-0 protection. Flash erase/program/status/JEDEC modes. Cartridge is used by *Net de Get: Minigame @ 100*. | Detailed behavior documented in Pan Docs, but rare. Flash command timing/status and persistence need an isolated device implementation and extensive tests. [Pan Docs MBC6](https://gbdev.io/pandocs/MBC6.html); [Nintendo Power GB Memory reference](https://iceboy.a-singer.de/doc/np_gb_memory.html). |
| **MBC7** | `$22` sensor+rumble+RAM+battery | Fixed bank 0; selectable ROM bank like MBC5 (Pan Docs says bank-0 mapping needs confirmation). `$A000–AFFF` is a register window, not flat RAM; `$B000–BFFF` appears to read `$FF` but needs confirmation. Two enable gates are required (writes in `$0000–1FFF` and `$4000–5FFF`); second gate is reported as enabled by `$40`. Register address uses bits 4–7 of A000 offset. | 256-byte 93LC56 serial EEPROM (16-bit words, shift-clocked command interface; EWEN/EWDS/READ/WRITE/ERASE/ERAL/WRAL); latched 2-axis accelerometer input (ADXL202E); rumble output. | EEPROM protocol is datasheet-grounded; sensor latch sequence and some register values are partly unconfirmed; numeric center/gravity are reported. Expose host sensor input with deterministic neutral default. [Pan Docs MBC7](https://gbdev.io/pandocs/MBC7.html), [93LC56 datasheet](https://ww1.microchip.com/downloads/en/DeviceDoc/21712C.pdf), [MBC7 research thread](https://gbdev.gg8.se/forums/viewtopic.php?id=448). |
| **MMM01** multicart | `$0B`, `$0C` (+RAM), `$0D` (+RAM+battery) | Starts unmapped with the final 32 KiB (menu) exposed at `$0000–7FFF`; menu programs extended registers and enters locked mapped mode. Mapped mode behaves like MBC1 with configurable ROM/RAM masks, extra game-select bank bits, mapping-enable, and optional “multiplex” wiring that trades RAM-bank bits for larger game ROM. Total cart up to 8 MiB ROM/128 KiB RAM; per-game and total sizes differ. | Optional shared banked SRAM (only a small subset of released carts use it); menu/game selection and locked mapper state must be save-state-visible. | Rich register behavior documented; RAM while unmapped, one mapped-mode edge, and one bank mapping detail are explicitly unverified. Test released multicarts where available. [Pan Docs MMM01](https://gbdev.io/pandocs/MMM01.html), [MMM01 source wiki](https://wiki.tauwasser.eu/view/MMM01). |
| **M161** multicart | No standard header code documented. Detect by a curated ROM database/signature or override, not by assuming `$0147`. | Entire `$0000–7FFF` is one selected 32 KiB ROM bank. A write in the ROM range selects from 8 banks using data low 3 bits; only the first write per power session takes effect. Starts at bank 0. | No SRAM. One-shot bank latch resets only on power cycle. | Documented via schematic/reverse engineering; only Mani 4-in-1 is known. [Pan Docs M161](https://gbdev.io/pandocs/M161.html), [M161 schematic](https://pics.tauwasser.eu/image/schematic-dmg-m161-m01-v10.pdDz). |
| **HuC1** | `$FF` | MBC5-like 6-bit ROM bank and at least 2-bit RAM bank. `$0000–1FFF` selects RAM vs IR mode: `$0E` selects IR, any other value selects RAM (not an MBC1-style RAM enable). `$A000–BFFF` is SRAM in RAM mode, IR control/status in IR mode; `$6000–7FFF` appears unused. | SRAM+battery; IR LED output and receiver input. Default IR input should be deterministic and configurable. | Behavior documented by reverse-engineering; old web claims that HuC1 is MBC1-like are inaccurate. [Pan Docs HuC1](https://gbdev.io/pandocs/HuC1.html), [jrra HuC1 notes](https://jrra.zone/blog/huc1.html). |
| **HuC3** | `$FE` | MBC5-like 7-bit ROM bank and RAM bank. `$0000–1FFF` chooses the A000 window mode: RAM read-only (`0`), RAM read/write (`$A`), RTC command/argument (`$B`), response (`$C`), semaphore (`$D`), IR (`$E`); other values are unmapped/open bus. RTC is a mailbox protocol to an MCU-like device, not MBC3's RTC register map. | SRAM+battery; clock/day counter, alarm/event storage, IR, tone/speaker hardware. | Core interface and several commands are documented/reverse-engineered; internal MCU, execution latency, alarm details, register map, tone behavior and mode leakage remain partly reported/uncertain. Emulate only observed contract initially; do not claim full MCU equivalence. [Pan Docs HuC-3](https://gbdev.io/pandocs/HuC3.html), [HuC-3 research thread](https://gbdev.gg8.se/forums/viewtopic.php?id=744). |
| **Pocket Camera** | `$FC` | MBC3-like ROM/RAM mapping: up to 64 ROM banks; `$4000–5FFF` values with bit 4 select camera registers, otherwise RAM bank. Camera registers mirror every `$80` bytes in A000. Capture trigger/status at `$A000`; other configuration registers mostly write-only. Reads from RAM while capture is active return `$00`; camera RAM writes have a PHI timing caveat on real hardware. | 128 KiB SRAM+battery (image/save data); camera sensor peripheral with configurable image input; capture busy duration based on exposure and mode; capture processing/dither/edge pipeline. | Reverse-engineered technical chapter with timing and register details. Host-camera acquisition should be optional; fixed input image and deterministic default are required for tests/replay. [Pan Docs Game Boy Camera](https://gbdev.io/pandocs/Gameboy_Camera.html), [upstream reverse-engineering source](https://github.com/AntonioND/gbcam-rev-engineer). |
| **Bandai TAMA5** | `$FD` | ROM bank upper bits plus two-register nibble interface at `$A000` (data) / `$A001` (register selector); unlock/status handshake and serialized nibble commands. Research reports 32-byte RAM, RTC register pages, and command windows. Do not model it as an MBC3 RTC: TAMA5 communicates with a TAMA6 4-bit MCU which mediates RTC, RAM/EEPROM and buzzer behavior. | Persistent small EEPROM/RAM; RTC and alarm; piezo speaker; TAMA6 MCU-like command processor. | Strongly reverse-engineered but not complete. Register map, command subsets and RTC edge cases are forum observations; MCU program ROM behavior is not fully modeled. Establish a minimum game-compatible profile and mark unsupported details. [mGBA Open Game Boy Documentation](https://mgba-emu.github.io/gbdoc/#mbc-tama5), [TAMA5 WIP research](https://gbdev.gg8.se/forums/viewtopic.php?id=469), [cartridge schematic](https://files.tauwasser.eu/sch/DMG-AOMJ-JPN.PDF). |
| **EMS multicart** | Heuristics: NUL-padded title `EMSMENU` or `GB16M`, or `$0147=$1B` and destination `$014A=$E1`. Header `$1B` alone normally means battery MBC5. Require a confident match/override before replacing standard MBC5 behavior. | Reported configure protocol: `$1000` write `$A5` enters config, `$98` exits; `$2000` latches bank value; `$7000` while configuring copies latch to an OR mask applied to ROM bank address bits. No outer SRAM bank. | MBC5-like RAM/battery behavior, but no reported outer SRAM bank. | Explicitly “to be verified”; Pan Docs says authentic EMS behavior has not been checked. Do not make heuristic the default for `$1B`. [Pan Docs Other MBCs / EMS](https://gbdev.io/pandocs/othermbc.html#ems), [verification issue](https://github.com/gbdev/pandocs/issues/423). |
| **Wisdom Tree** | Header heuristic: title `WISDOM TREE` and `$0147=$00`, `$0148=$00`, ROM >32 KiB; another proposed signature is `$0147=$C0`, `$014A=$D1`. User override/known ROM database preferred. | Whole `$0000–7FFF` 32 KiB ROM window switches as one unit. Bank number is taken from address low byte (`A7–A0`), not write data; writes in ROM area select bank. Vectors/header often need to be duplicated across banks. | No standard save RAM documented. | Documented mapper principle; Pan Docs detection “magic values” are explicitly a proposal, not an adopted standard. [Pan Docs Other MBCs / Wisdom Tree](https://gbdev.io/pandocs/othermbc.html#wisdom-tree). |
| **Bung multicart / flash cart** | `$0147=$BE` is a proposed signature, but not sufficient to know exact hardware/revision. Pan Docs only says Bung mappers are reported to exist. | Archived report describes power-up MBC5-like behavior plus MBC1 16/8 mode, selection via `$6000–7FFF`, and reconfiguration registers at `$A000/$A100` when `$C0` is written to `$0000–1FFF`. Per-game ROM/RAM offsets and RAM availability are programmed by a menu. Treat this as a reported model, not a universal Bung spec. | Flash storage plus SRAM; menu-defined RAM usage/bank offset and flash ROM offset. Persistence format depends on the specific board. | Limited archived reverse-engineering source; no canonical Pan Docs register specification. [Pan Docs Other MBCs](https://gbdev.io/pandocs/othermbc.html), [archived Bung multicart notes](https://archive.gbdev.io/reinerziegler/bungcart.txt). |
| **Sachen, Sintax, Vast Fame and other unlicensed mappers** | No reliable standard IDs in the downloaded header table; use database/signatures or override. Header code `$BE` is proposed for Bung, not a general unlicensed umbrella. | Unknown per mapper/revision. Research each separately; never funnel to a “generic unlicensed” behavior without evidence. | Varies / unknown. | Listed as unlicensed mapper families by the [mGBA Open Game Boy Documentation](https://mgba-emu.github.io/gbdoc/#mbc-unlicensed), without enough detail here to specify implementation. Research-only until a trustworthy spec and tests are found. |
| **MBC4** | No known released cartridge or standard header type. | No grounded register map or verified behavior. MBC5 is the next documented Nintendo MBC; do not infer MBC4 from numbering. | Unknown. | Pan Docs says MBC4 was not used in released cartridges; available documentation does not establish an implementable hardware contract. Keep a research entry only. [Pan Docs MBC5](https://gbdev.io/pandocs/MBC5.html), [mGBA Open Game Boy Documentation](https://mgba-emu.github.io/gbdoc/#mbc). |

### Additional classification notes

- Official type-code inventory and RAM/ROM size tables are in the downloaded
  [`The_Cartridge_Header.md`](reference/pandocs/The_Cartridge_Header.md#0147--cartridge-type)
  and the upstream [Pan Docs cartridge header](https://gbdev.io/pandocs/The_Cartridge_Header.html).
  The commonly defined IDs run from `$00–$22`, plus `$FC–$FF`; multicart
  heuristics add candidates, not official type declarations.
- ROM size codes `$00–$08` are powers of two; `$52–$54` (72/80/96 banks) are
  listed only in unofficial documentation and Pan Docs says their source and
  existence are unknown. Do not mistake those codes for mapper variants.
- RAM-size code `$01` is similarly disputed: unofficial sources call it 2 KiB,
  but Pan Docs says no 2 KiB cartridge RAM chip is known; homebrew may use the
  code erroneously. Preserve raw header fields and let mapper policy decide.
- Rumble is an output event, not a save device. IR, camera input, accelerometer,
  buzzer, and speaker likewise need explicit peripheral interfaces rather than
  hidden frontend dependencies.

## Identification and ambiguity policy

1. Parse and retain all raw header bytes, ROM length/hash, title, manufacturer,
   destination, type, ROM-size, and RAM-size fields. Do not throw away
   contradictory metadata after selecting a candidate.
2. Map unambiguous official type codes to their family plus feature flags
   (battery, RTC, rumble, sensor, etc.). Keep board wiring variants separate
   from mapper family (MBC1 standard/large/MBC1M; MBC3/MBC30).
3. Use narrowly scoped secondary probes only where evidence warrants them:
   MBC1M bank headers/content; MBC30 known game identity/capacity; EMS and
   Wisdom Tree title/header signatures; M161 and Bung curated signatures.
   Record which evidence selected the profile and its confidence.
4. If evidence conflicts, return an “ambiguous/unsupported mapper” result with
   candidates. Let a library database or explicit user override choose a
   profile. Never silently assume ROM-only.
5. A file whose length differs from `$0148`, a bad header checksum, or a known
   bad dump should produce warnings and diagnostic context; it should not by
   itself rewrite mapper identity.

## Proposed internal mapper API

Keep mapper behavior behind the emulated cartridge bus as required by the
architecture in `DESIGN.md`. Suggested C++20 shape (names illustrative):

```cpp
struct CartridgeBus {
    virtual std::uint8_t read(std::uint16_t address) = 0;
    virtual void write(std::uint16_t address, std::uint8_t value) = 0;
};

struct CartridgeMapper {
    virtual std::uint8_t read(std::uint16_t address) = 0;
    virtual void write(std::uint16_t address, std::uint8_t value) = 0;
    virtual void tick(std::uint64_t elapsed_t_cycles) = 0;
    virtual void reset(ResetKind kind) = 0;
    virtual PersistentState export_persistent() const = 0;
    virtual bool import_persistent(const PersistentState&, Diagnostics&) = 0;
    virtual SaveState save_state() const = 0;
    virtual bool load_state(const SaveState&, Diagnostics&) = 0;
    virtual MapperInfo info() const = 0;
};
```

Do not make this exact virtual interface a hard requirement; preserve these
boundaries and semantics:

- **Read/write bus:** receive the full 16-bit address and value so address-line
  aliases, MBC2 A8 decoding, address-based Wisdom Tree banking, and split windows
  are representable. Return a byte from the selected device; central bus policy
  can choose open-bus defaults, but mapper-specific undriven bits must be
  expressible.
- **Cycle advancement:** use emulated T-cycles for RTC progression, flash busy
  status, camera capture, EEPROM write completion, and MCU/mailbox latency.
  Advancement must be deterministic for a given emulated timeline.
- **Peripheral ports:** inject small interfaces for `RtcClock`, `Eeprom`,
  `Flash`, `AccelerometerInput`, `CameraImageSource`, `InfraredPort`, and
  `RumbleSink`/`ToneSink`. Null/default devices must be deterministic (neutral
  sensor, no received IR, no-op output, fixed camera frame). Side effects are
  emitted as timestamped events when useful; mapper code must not depend on UI,
  wall-clock APIs, or Steam.
- **Persistent state vs save state:** battery RAM, EEPROM, flash contents and
  protection, RTC live counters/halt/carry and persisted time anchor belong in
  a mapper-aware persistent payload. Volatile bank registers, RTC latch
  snapshots, serial shift phases, flash command/status state, sensor latch,
  capture progress, and MCU/mailbox phase belong in versioned save states.
  Persistent data must not be overwritten by loading a save state.
- **Metadata:** `MapperInfo` reports family, wiring variant, header code,
  features, identification evidence/confidence, peripheral availability,
  persistence regions/sizes, and known limitations.
- **Factory:** resolve `CartridgeHeader + ROM evidence + database/override` to
  either a concrete mapper/profile or a diagnostic failure. Unknown IDs must
  not instantiate ROM-only. Keep policy for inferred variants outside mapper
  register code.
- **ROM/RAM storage:** mapper references immutable ROM plus bounded writable
  memories/devices; bank translation and address masking stay in the mapper.
  Preserve actual chip-size wrapping/masking where documented rather than
  applying one generic modulo rule to every family.

## Phased implementation order

1. **Mapper boundary and metadata** — separate image/header parsing,
   identification, mapper state, storage, peripheral injection, persistence,
   and save-state hooks. Add explicit unsupported/ambiguous diagnostics. Keep
   behavior parity for currently supported ROM-only/MBC1 cases while refactoring.
2. **Core licensed families** — finish No-MBC RAM, MBC1 standard and large-ROM
   wiring, then MBC1M; add MBC2 nibble RAM and MBC3 basic/RAM/RTC. Cover header
   flags and all size boundaries before moving on.
3. **Broad common compatibility** — MBC5 normal/rumble, expanded MBC30, then
   MMM01 and M161 multicarts. Include battery save formats and state roundtrips.
4. **Dedicated devices** — MBC7 EEPROM+accelerometer+rumble; MBC6 flash; Pocket
   Camera capture+image input; HuC1 IR; HuC3 RTC/mailbox/IR/tone in verified
   increments. Keep each peripheral testable without a game ROM or frontend.
5. **Rare/reported boards** — TAMA5 with a documented minimum protocol and
   clearly tracked unknowns; EMS and Bung behind opt-in/strong-identification
   profiles; Wisdom Tree; investigate Sachen/Sintax/Vast Fame. Do not label
   reverse-engineered guesses as accurate support.
6. **Research gate** — MBC4 remains catalogued but unimplemented until a
   reproducible register description or hardware-tested ROM/spec exists. Revisit
   when better primary evidence is available.

Every phase needs unit tests and compatibility results before its mapper is
described as supported. Test-ROM licenses and redistribution terms must be
reviewed; keep external ROM assets out of releases unless permitted, per
[`DESIGN.md`](../DESIGN.md#testing-strategy).

## Test matrix

Use generated bank-pattern ROMs for deterministic unit tests, then permitted
public test ROMs, known commercial/homebrew images held by testers, and (where
possible) physical cartridge comparisons. Every test result should identify
mapper profile, ROM hash, hardware mode, reference version, and unresolved
differences.

| Test group | Minimum cases / pass conditions |
| --- | --- |
| Loader and identification | Every official `$0147` code and unsupported code; raw header retention; ROM/RAM size codes including `$52–54` and disputed RAM `$01`; file shorter/longer than declared size; invalid checksum; truncated header; database/override precedence; ambiguous MBC1M/MBC30/EMS/Wisdom Tree/M161/Bung cases; unknown never falls back silently. |
| Bank-window fundamentals | Per mapper, verify reset bank(s), low/high boundary addresses, every register range and alias, ignored bits, write-only controls, bank-zero behavior, bank masking/open-bus policy, short/non-power-of-two images, all populated ROM bank identities, reads outside device windows, and `$A000–BFFF` windows. |
| RAM and persistence | Disabled reads/writes; enable/disable sequences; bank isolation and wrap/mask behavior; exact capacities; MBC2 512 nibble cells and echo; battery vs non-battery metadata; RAM/EEPROM/flash import/export size validation; corrupted/truncated payload; atomic save interruption; loading states never clobbers persistent data. |
| MBC1 variants | Standard mode 0/1 ROM/RAM behavior; zero low register; full 5-bit translation before physical mask; 1 MiB+ large-ROM wiring; RAM size constraints; MBC1M bank `$10/$20/$30` selection and per-game fixed window; heuristic false positives and override. |
| RTCs | MBC3 latch only on 0→1 sequence; stable latched reads while live clock advances; seconds/minutes/hours/day carry, halt and carry-clear; RTC access gating; invalid writes/masking; MBC30 expanded banks/RAM; save/load and power-cycle persistence; emulated-time determinism and optional wall-time catch-up policy. |
| MBC5 and output | 9th ROM bank bit, bank 0 in switchable window, all 16 RAM banks; rumble bit 3 separation from RAM bank; rumble transitions and no attached sink; CGB double-speed cycle advancement. |
| MBC6 flash | Independent A/B ROM and RAM bank windows; ROM/flash select; enable/write-protect gates; AA/55 command unlocks; ID/status modes; program and sector/chip/hidden-region erase; 128-byte alignment/commit; busy/complete/timeout status; protected sector 0; reset/save-state during command; persistence after restart. |
| MBC7 serial EEPROM and sensor | Both RAM enables; register address aliases; accelerometer erase/latch/read and neutral default; 93LC56 bit order, CS/CLK/DI/DO, EWEN/EWDS, read/write/erase/all operations, write busy/ready; EEPROM persistence; rumble output; restore mid-serial transaction. |
| Multicarts | MMM01 menu boot from final 32 KiB, mapping lock, masks, game selection, multiplex mode, MBC1-compatible game mapping, RAM sharing; M161 whole 32 KiB switch, data mask and exactly one write per power cycle; per-game header/vector tests. |
| HuC and alternate interfaces | HuC1 SRAM-vs-IR mode, transmitter and received-light states; HuC3 RAM read-only/read-write, mode `$B/$C/$D` handshake, command completion and RTC persistence, IR and tone sinks; unsupported modes and leaked/open-bus bits policy. |
| Camera and TAMA5 | Pocket Camera mirrored registers, read/write behavior, trigger/abort/busy timing, RAM visibility while capturing, image conversion determinism and image-source failure; TAMA5 unlock/status handshake, nibble RAM read/write, RTC pages, alarms, tone, reset and save-state mid-command. Unverified cases must be labeled rather than asserted as pass. |
| Reported/unlicensed mappings | EMS candidate detection vs ordinary MBC5 `$1B`; configure protocol and OR mask; Wisdom Tree address-derived bank, full-window switching, duplicated entry/header cases; Bung MBC1/MBC5 mode switch and `$A000/$A100` setup; no behavior inferred for other unlicensed families absent evidence. |
| Integration and determinism | CPU reads/writes through machine bus, DMA from all mapper windows, reset/power-cycle distinctions, state serialization/version compatibility, timestamped output events, no-device operation, replay same inputs/cycles yields same mapper state and outputs. |
| External compatibility | Appropriate Mooneye/Blargg and mapper-specific tests where available; representative MBC1/2/3/5 games and peripherals; reports against hardware or trusted emulator behavior. Review licenses before fetching, distributing, or bundling assets. |

## References

- Local downloaded references: [`docs/REFERENCES.md`](REFERENCES.md),
  [`MBCs.md`](reference/pandocs/MBCs.md), [`MBC1.md`](reference/pandocs/MBC1.md),
  and [`The_Cartridge_Header.md`](reference/pandocs/The_Cartridge_Header.md).
  These downloaded chapters are an incomplete snapshot; follow upstream links
  below for missing mapper chapters.
- [Pan Docs: MBC overview](https://gbdev.io/pandocs/MBCs.html)
- [Pan Docs: cartridge header](https://gbdev.io/pandocs/The_Cartridge_Header.html)
- [Pan Docs mapper chapters](https://gbdev.io/pandocs/MBC1.html),
  [MBC2](https://gbdev.io/pandocs/MBC2.html),
  [MBC3/MBC30](https://gbdev.io/pandocs/MBC3.html),
  [MBC5](https://gbdev.io/pandocs/MBC5.html),
  [MBC6](https://gbdev.io/pandocs/MBC6.html),
  [MBC7](https://gbdev.io/pandocs/MBC7.html),
  [MMM01](https://gbdev.io/pandocs/MMM01.html),
  [M161](https://gbdev.io/pandocs/M161.html),
  [HuC1](https://gbdev.io/pandocs/HuC1.html),
  [HuC3](https://gbdev.io/pandocs/HuC3.html),
  [Other MBCs (EMS/Wisdom Tree)](https://gbdev.io/pandocs/othermbc.html),
  [Game Boy Camera](https://gbdev.io/pandocs/Gameboy_Camera.html).
- [Open Game Boy Documentation Project](https://mgba-emu.github.io/gbdoc/)
  (mGBA; useful independent survey of official, special-purpose, and unlicensed
  mapper families).
- [TAMA5 reverse-engineering discussion](https://gbdev.gg8.se/forums/viewtopic.php?id=469);
  [HuC-3 reverse-engineering discussion](https://gbdev.gg8.se/forums/viewtopic.php?id=744);
  [EMS verification issue](https://github.com/gbdev/pandocs/issues/423);
  [archived Bung hardware notes](https://archive.gbdev.io/reinerziegler/bungcart.txt).
