# Emulator development references

The following technical references were consulted for the initial core design.
Downloaded Pan Docs chapters are kept under `docs/reference/pandocs/` for
developers; they are not linked into or copied to application builds.

## Downloaded Pan Docs chapters

The files in `docs/reference/pandocs/` were downloaded from the
[Pan Docs repository](https://github.com/gbdev/pandocs), whose documentation is
released under [CC0](https://github.com/gbdev/pandocs/blob/master/LICENSE).
They cover CPU opcodes/registers, memory mapping, cartridge headers and MBCs,
power-up state, interrupts, timers, LCD/PPU basics, audio registers, joypad,
serial, and OAM DMA. Consult the upstream source for updates and surrounding
chapters.

## Additional online references

- [Pan Docs online book](https://gbdev.io/pandocs/) — comprehensive community
  hardware reference, especially PPU timing, CGB behavior, and obscure hardware
  details.
- [Game Boy: Complete Technical Reference](https://gekkio.fi/files/gb-docs/gbctr.pdf)
  — emulator-focused hardware reference.
- [SM83 opcode tables](https://gbdev.io/gb-opcodes/optables/) and
  [RGBDS `gbz80` reference](https://rgbds.gbdev.io/docs/gbz80.7) — opcode
  semantics, flags, and cycle counts.
- [Mooneye GB test suite](https://github.com/Gekkio/mooneye-gb) — public
  hardware-oriented tests; review its license and test-ROM redistribution terms
  before copying assets into the project or release.
- [Blargg's Game Boy test ROMs](https://github.com/retrio/gb-test-roms) — useful
  CPU/PPU/timing tests; review upstream licensing before redistributing any
  binaries.

Hardware behavior will be implemented against more than one reference where
possible and validated against test ROMs. Documentation is guidance, not a
substitute for tests on real hardware or careful handling of known inaccuracies.
