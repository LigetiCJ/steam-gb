// SPDX-License-Identifier: Apache-2.0

#include "steamgb/memory_bus.hpp"
#include "steamgb/ppu.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::filesystem::path make_rom() {
    const auto path = std::filesystem::temp_directory_path() / "steamgb-ppu-test.gb";
    std::vector<std::uint8_t> rom(0x8000U, 0);
    rom[0x147] = 0;
    rom[0x148] = 0;
    rom[0x149] = 0;
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(checksum - rom[address] - 1U);
    }
    rom[0x14D] = checksum;
    std::ofstream output(path, std::ios::binary);
    output.write(
        reinterpret_cast<const char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    return path;
}

void test_modes_and_access(steamgb::MemoryBus& bus) {
    check(bus.read8(0xFF40) == 0x91, "bus starts with DMG post-boot LCDC value");
    check(bus.read8(0xFF41) == 0x85 && bus.read8(0xFF44) == 0,
          "bus starts at the documented DMG STAT/LY handoff snapshot");
    check(bus.read8(0xFF47) == 0xFC, "bus starts with DMG post-boot BGP value");
    check(bus.read8(0xFF42) == 0 && bus.read8(0xFF43) == 0 &&
              bus.read8(0xFF45) == 0,
          "bus starts with post-boot scroll and LYC values");
    bus.tick(3);
    check((bus.read8(0xFF41) & 3U) == 1U && bus.read8(0xFF44) == 0,
          "post-boot LY-reset interval remains in mode 1 for its final dots");
    bus.tick(1);
    check((bus.read8(0xFF41) & 3U) == 2U && bus.read8(0xFF44) == 0,
          "post-boot handoff reaches line 0 mode 2 after four dots");
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0x5A);
    bus.write8(0xFE00, 0xA5);
    bus.write8(0xFF40, 0x80);
    check((bus.read8(0xFF41) & 3U) == 0U, "LCD enable starts line 0 in mode 0");
    check(bus.read8(0xFE00) == 0xA5, "OAM remains accessible during initial mode 0");
    bus.write8(0xFE00, 0x11);
    bus.tick(77);
    check((bus.read8(0xFF41) & 3U) == 0U,
          "LCD enable starts line 0 in mode 0");
    bus.tick(1);
    check((bus.read8(0xFF41) & 3U) == 3U,
          "line 0 transitions from mode 0 to mode 3 at dot 80");
    check(bus.read8(0xFE00) == 0xFF, "OAM is blocked during mode 3");
    bus.write8(0xFE00, 0xA5);
    check(bus.read8(0x8000) == 0xFF, "VRAM reads are blocked in mode 3");
    bus.write8(0x8000, 0x33);
    bus.tick(172);
    check((bus.read8(0xFF41) & 3U) == 0U, "mode 0 starts at dot 252");
    check(bus.read8(0x8000) == 0x5A, "blocked VRAM writes do not modify VRAM");
    check(bus.read8(0xFE00) == 0x11, "blocked OAM writes do not modify OAM");
    bus.tick(204);
    check(bus.read8(0xFF44) == 1 && (bus.read8(0xFF41) & 3U) == 2U,
          "the LCD-enable startup phase makes line 0 two dots shorter");

    bus.write8(0xFF40, 0);
    bus.write8(0xFF43, 5);
    bus.write8(0xFF40, 0x80);
    bus.tick(80);
    check((bus.read8(0xFF41) & 3U) == 3U,
          "line 0 reaches mode 3 at dot 80 after the startup phase");
    bus.tick(174);
    check((bus.read8(0xFF41) & 3U) == 3U,
          "fine SCX extends mode 3 beyond its fixed baseline");
    bus.tick(1);
    check((bus.read8(0xFF41) & 3U) == 0U,
          "mode 0 begins after the SCX fine-scroll penalty");
}

void test_stat_read_windows() {
    steamgb::Ppu mode2_to_mode3;
    (void)mode2_to_mode3.tick(4);  // Handoff to line 0, mode 2, dot 0.
    (void)mode2_to_mode3.tick(76); // Mode 2, dot 76.
    const auto mode2_context = mode2_to_mode3.begin_status_read();
    (void)mode2_to_mode3.tick(4);
    check((mode2_to_mode3.read_status(mode2_context) & 3U) == 2U,
          "STAT mode 2-to-3 transition reads latch the pre-transition mode");
    const auto post_mode2_context = mode2_to_mode3.begin_status_read();
    (void)mode2_to_mode3.tick(4);
    check((mode2_to_mode3.read_status(post_mode2_context) & 3U) == 3U,
          "STAT reads in the M-cycle after mode 2-to-3 see mode 3");

    steamgb::Ppu mode0_to_mode2;
    (void)mode0_to_mode2.tick(4);
    (void)mode0_to_mode2.tick(80);  // Mode 3 begins.
    (void)mode0_to_mode2.tick(172); // Mode 0 begins at dot 252.
    (void)mode0_to_mode2.tick(200); // Dot 452, four dots before line end.
    const auto mode0_context = mode0_to_mode2.begin_status_read();
    (void)mode0_to_mode2.tick(4);
    check((mode0_to_mode2.read_status(mode0_context) & 7U) == 0U,
          "STAT mode 0-to-2 keeps the falling coincidence result POST");
    check((mode0_to_mode2.read_register(0xFF41) & 7U) == 2U,
          "live STAT has POST mode and coincidence after the line edge");
    check(mode0_to_mode2.read_register(0xFF44) == 1U,
          "LY reads have no STAT mode-bit PRE window");

    steamgb::Ppu coincidence_turns_on;
    (void)coincidence_turns_on.write_register(0xFF40, 0);
    (void)coincidence_turns_on.write_register(0xFF45, 1);
    (void)coincidence_turns_on.write_register(0xFF40, 0x80);
    (void)coincidence_turns_on.tick(80);
    (void)coincidence_turns_on.tick(172);
    (void)coincidence_turns_on.tick(200);
    const auto coincidence_context =
        coincidence_turns_on.begin_status_read();
    (void)coincidence_turns_on.tick(4);
    check((coincidence_turns_on.read_status(coincidence_context) & 7U) == 0U,
          "STAT read keeps rising coincidence PRE on the LY boundary");
    check((coincidence_turns_on.read_register(0xFF41) & 7U) == 6U,
          "live STAT exposes the new LY/LYC match after the edge");

    steamgb::Ppu mode3_to_mode0_final_dot;
    (void)mode3_to_mode0_final_dot.tick(4);
    (void)mode3_to_mode0_final_dot.tick(80);
    (void)mode3_to_mode0_final_dot.tick(168); // Dot 248; WODU is +3.556 dots.
    const auto final_dot_context =
        mode3_to_mode0_final_dot.begin_status_read();
    (void)mode3_to_mode0_final_dot.tick(4);
    check((mode3_to_mode0_final_dot.read_status(final_dot_context) & 3U) == 3U,
          "mode 3-to-0 on the sample dot reads PRE");

    steamgb::Ppu mode3_to_mode0_t3;
    (void)mode3_to_mode0_t3.tick(4);
    (void)mode3_to_mode0_t3.tick(80);
    (void)mode3_to_mode0_t3.tick(169); // Dot 249; WODU is +2.556 dots.
    const auto t3_context = mode3_to_mode0_t3.begin_status_read();
    (void)mode3_to_mode0_t3.tick(4);
    check((mode3_to_mode0_t3.read_status(t3_context) & 3U) == 0U,
          "mode 3-to-0 WODU at T3+2.556 dots reads POST");

    steamgb::Ppu mode3_to_mode0_t2;
    (void)mode3_to_mode0_t2.tick(4);
    (void)mode3_to_mode0_t2.tick(80);
    (void)mode3_to_mode0_t2.tick(170); // Dot 250; WODU is +1.556 dots.
    const auto t2_context = mode3_to_mode0_t2.begin_status_read();
    (void)mode3_to_mode0_t2.tick(4);
    check((mode3_to_mode0_t2.read_status(t2_context) & 3U) == 0U,
          "mode 3-to-0 WODU at T2+1.556 dots reads POST");
}

void test_lcd_on_cpu_write_phase() {
    steamgb::Ppu ppu;
    (void)ppu.write_register(0xFF40, 0);
    (void)ppu.tick(3); // Bus reaches the T4F LCDC write callback while off.
    (void)ppu.cpu_write_register(0xFF40, 0x80);
    (void)ppu.tick(1); // Finish the four-T-cycle CPU write M-cycle.
    (void)ppu.tick(75);
    check((ppu.read_register(0xFF41) & 3U) == 0U,
          "CPU-phase LCD-on remains in mode 0 before dot 80");
    (void)ppu.tick(1);
    check((ppu.read_register(0xFF41) & 3U) == 3U,
          "CPU-phase LCD-on reaches mode 3 at dot 80");
    (void)ppu.tick(171);
    check((ppu.read_register(0xFF41) & 3U) == 3U,
          "CPU-phase LCD-on remains in mode 3 through dot 251");
    (void)ppu.tick(1);
    check((ppu.read_register(0xFF41) & 3U) == 0U,
          "CPU-phase LCD-on reaches mode 0 at dot 252");
    (void)ppu.tick(203);
    check(ppu.read_register(0xFF44) == 0U,
          "CPU-phase first line has not advanced LY before dot 455");
    (void)ppu.tick(1);
    check(ppu.read_register(0xFF44) == 1U,
          "CPU-phase LCD-on first line ends at the 456-dot boundary");
}

void test_oam_lock_at_visible_line_boundary() {
    steamgb::Ppu visible_line;
    (void)visible_line.write_register(0xFF40, 0);
    visible_line.cpu_write_oam(0xFE00, 0x5A);
    (void)visible_line.write_register(0xFF40, 0x80);
    (void)visible_line.tick(78);  // Dot 80, Mode 3.
    (void)visible_line.tick(172); // Dot 252, Mode 0.
    (void)visible_line.tick(203); // Dot 455, LY and STAT still line 0/Mode 0.
    check(visible_line.ly() == 0U && visible_line.mode() == 0U,
          "OAM lock lookahead leaves LY and STAT mode unchanged at dot 455");
    check(visible_line.cpu_read_oam(0xFE00) == 0xFFU,
          "OAM locks on the T3R sample before visible-line Mode 2");
    visible_line.cpu_write_oam(0xFE00, 0xA5);
    (void)visible_line.tick(1);
    check(visible_line.ly() == 1U && visible_line.mode() == 2U,
          "the regular LY/STAT Mode-2 edge remains at dot 456");
    (void)visible_line.write_register(0xFF40, 0);
    check(visible_line.cpu_read_oam(0xFE00) == 0xA5U,
          "T3R read lookahead does not move the T4F OAM write lock");

    steamgb::Ppu vblank_line;
    vblank_line.cpu_write_oam(0xFE00, 0x33);
    (void)vblank_line.tick(4);
    (void)vblank_line.tick(143U * 456U + 455U);
    check(vblank_line.ly() == 143U && vblank_line.mode() == 0U,
          "VBlank-boundary control reaches LY 143 dot 455");
    check(vblank_line.cpu_read_oam(0xFE00) == 0x33U,
          "OAM remains accessible before the incoming VBlank line");
}

void test_scx_hblank_timing(steamgb::MemoryBus& bus) {
    constexpr std::array<std::uint8_t, 5> fine_scroll_values{0, 1, 4, 5, 7};
    for (const auto fine_scx : fine_scroll_values) {
        bus.write8(0xFF40, 0);
        bus.write8(0xFF43, fine_scx);
        bus.write8(0xFF40, 0x80);

        // LCD-enable startup begins at dot 2; mode 3 still starts at dot 80.
        bus.tick(77);
        check((bus.read8(0xFF41) & 3U) == 0U,
              "LCD-enable startup remains in mode 0 before dot 80");
        bus.tick(1);
        check((bus.read8(0xFF41) & 3U) == 3U,
              "fine SCX does not move the mode-3 start");

        const auto mode3_dots = static_cast<std::uint32_t>(172U + fine_scx);
        bus.tick(mode3_dots - 1U);
        check((bus.read8(0xFF41) & 3U) == 3U,
              "fine SCX extends mode 3 by its documented dot count");
        bus.tick(1);
        check((bus.read8(0xFF41) & 3U) == 0U,
              "mode 0 begins after the fine-SCX mode-3 penalty");

        const auto hblank_dots = static_cast<std::uint32_t>(204U - fine_scx);
        bus.tick(hblank_dots - 1U);
        check(bus.read8(0xFF44) == 0 && (bus.read8(0xFF41) & 3U) == 0U,
              "fine SCX shortens HBlank without advancing LY early");
        bus.tick(1);
        check(bus.read8(0xFF44) == 1 && (bus.read8(0xFF41) & 3U) == 2U,
              "the fixed 456-dot line advances LY after fine-SCX HBlank");
    }
}

void test_stat_and_vblank(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0xFF43, 0);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF41, 0x08); // Mode 0 source only.
    bus.write8(0xFF40, 0x80);
    bus.write8(0xFF0F, 0);
    bus.tick(250);
    check((bus.read8(0xFF0F) & 0x02U) != 0, "mode 0 STAT edge requests LCD STAT");

    bus.write8(0xFF0F, 0);
    bus.tick(1);
    check((bus.read8(0xFF0F) & 0x02U) == 0, "STAT line does not retrigger while high");
    bus.tick(203);
    check((bus.read8(0xFF41) & 3U) == 2U, "line transition leaves mode 0");
    bus.write8(0xFF41, 0);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF40, 0);
    bus.write8(0xFF45, 2);
    bus.write8(0xFF40, 0x80);
    bus.write8(0xFF0F, 0);
    bus.tick(454);
    check(bus.read8(0xFF44) == 1, "LY advances at line boundary");
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF41, 0x40);
    bus.tick(455);
    check((bus.read8(0xFF0F) & 0x02U) == 0, "LYC interrupt waits for a match");
    bus.tick(1);
    check((bus.read8(0xFF44) == 2) && (bus.read8(0xFF0F) & 0x02U) != 0,
          "LYC equality edge requests LCD STAT");

    bus.write8(0xFF41, 0);
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF40, 0);
    bus.write8(0xFF40, 0x80);
    bus.write8(0xFF0F, 0);
    bus.tick(454U + 142U * 456U);
    check(bus.read8(0xFF44) == 143, "LY advances through visible lines");
    bus.tick(456);
    check(bus.read8(0xFF44) == 144 && (bus.read8(0xFF41) & 3U) == 1U,
          "VBlank begins at LY 144");
    check((bus.read8(0xFF0F) & 0x01U) != 0, "VBlank entry requests VBlank IF");
    check(bus.consume_frame_ready(), "completed frame is announced at VBlank");
    check(!bus.consume_frame_ready(), "frame-ready flag is consumed once");
}

void test_dmg_mode2_interrupt_pulse(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    bus.tick(4U + 453U);
    bus.write8(0xFF41, 0x20);
    bus.write8(0xFF0F, 0);
    check((bus.read8(0xFF0F) & 2U) == 0, "Mode 2 IRQ is clear before RUTU");
    bus.tick(1);
    check((bus.read8(0xFF0F) & 2U) != 0, "RUTU raises the Mode 2 IRQ");
    check(bus.read8(0xFF44) == 0 && (bus.read8(0xFF41) & 3U) == 0U,
          "the Mode 2 IRQ leads readable LY and STAT");
    bus.write8(0xFF0F, 0);
    bus.tick(2);
    check(bus.read8(0xFF44) == 1 && (bus.read8(0xFF41) & 3U) == 2U &&
              (bus.read8(0xFF0F) & 2U) == 0,
          "the visible Mode 2 transition does not request a second IRQ");
    bus.tick(2);
    bus.write8(0xFF41, 0);
    bus.write8(0xFF41, 0x20);
    check((bus.read8(0xFF0F) & 2U) == 0,
          "the four-dot Mode 2 IRQ pulse ends before the OAM scan does");
}

void test_dmg_mode2_interrupt_dispatch(steamgb::Cartridge& cartridge) {
    const auto dispatch_cycles = [&](std::uint32_t start_dot, bool halt) {
        steamgb::MemoryBus bus(cartridge);
        steamgb::Cpu cpu;
        cpu.reset_dmg();
        cpu.registers().pc = 0xFF80;
        bus.write8(0xFF80, 0xFB); // EI.
        bus.write8(0xFF81, 0x00); // NOP.
        bus.write8(0xFF82, halt ? 0x76 : 0x00);
        bus.write8(0xFF83, 0x00);
        bus.tick(4U + start_dot);
        bus.write8(0xFF0F, 0);
        bus.write8(0xFFFF, 0x02);
        bus.write8(0xFF41, 0x20);
        for (int instruction = 0; instruction < 4; ++instruction) {
            (void)cpu.step(bus);
        }
        const auto interrupted_pc = cpu.registers().pc;
        const auto duration = cpu.step(bus);
        check(cpu.registers().pc == 0x0048 && cpu.registers().sp == 0xFFFC &&
                  bus.read8(0xFFFC) == (interrupted_pc & 0xFFU) &&
                  bus.read8(0xFFFD) == (interrupted_pc >> 8U),
              "Mode 2 dispatch still pushes the interrupted PC and selects STAT");
        return duration;
    };

    check(dispatch_cycles(440, false) == 16,
          "running CPU overlaps vector fetch when IF arrives by T2");
    check(dispatch_cycles(439, false) == 20,
          "running CPU misses the overlap when IF arrives after T2");
    check(dispatch_cycles(440, true) == 20,
          "HALT wake does not overlap with a running instruction's fetch");
}

void test_mode1_stat_source_can_be_enabled_during_vblank(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    bus.write8(0xFF0F, 0);
    check((bus.read8(0xFF41) & 0x03U) == 1U,
          "post-boot PPU handoff is in mode 1");
    bus.write8(0xFF41, 0x10);
    check((bus.read8(0xFF0F) & 0x02U) != 0,
          "enabling mode-1 STAT while mode 1 is active requests STAT");
}

void test_stat_irq_blocking_two_rounds(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    bus.write8(0xFF0F, 0);

    // Reach VBlank as test_round1 does, then enable mode 1 while it is active.
    bus.tick(4U + 143U * 456U + 456U);
    check(bus.read8(0xFF44) == 144U && (bus.read8(0xFF41) & 3U) == 1U,
          "STAT blocking round 1 starts in VBlank mode 1");
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF41, 0x10);
    check((bus.read8(0xFF0F) & 0x02U) != 0,
          "round 1 enables an already-active mode-1 source and gets an edge");

    // Acknowledge round 1 as the interrupt handler would. Enabling the other
    // sources must not edge again while mode 1 already holds the OR line high.
    bus.write8(0xFF0F, 0);
    bus.write8(0xFF41, 0x78);
    check((bus.read8(0xFF0F) & 0x02U) == 0,
          "round 2 does not retrigger while mode 1 already holds STAT high");
    bus.write8(0xFF45, 0);
    bus.tick(10U * 456U);
    check(bus.read8(0xFF44) == 0U && (bus.read8(0xFF41) & 0x07U) == 0x06U,
          "LYC=0 is active at line 0 mode 2 after the VBlank wrap");

    // This mirrors round 2: set LYC to each visible LY in mode 2 and wait
    // through mode 3 to mode 0. LYC keeps the shared line high through mode 3,
    // so the adjacent mode sources must not create a fresh edge.
    for (std::uint16_t line = 0; line < 144U; ++line) {
        check(bus.read8(0xFF44) == line && (bus.read8(0xFF41) & 3U) == 2U,
              "round 2 observes each LY match during mode 2");
        check((bus.read8(0xFF41) & 0x04U) != 0,
              "round 2 keeps the LYC source active before mode 3");
        bus.tick(252);
        check((bus.read8(0xFF41) & 3U) == 0U,
              "round 2 reaches mode 0 after passing through mode 3");
        check((bus.read8(0xFF0F) & 0x02U) == 0,
              "overlapping mode and LYC sources block another STAT edge");

        if (line + 1U < 144U) {
            bus.write8(0xFF45, static_cast<std::uint8_t>(line + 1U));
            bus.tick(204);
            check(bus.read8(0xFF44) == line + 1U &&
                      (bus.read8(0xFF41) & 3U) == 2U,
                  "round 2 advances to the next LY match without dropping STAT");
            check((bus.read8(0xFF0F) & 0x02U) == 0,
                  "the next mode-2 source remains blocked by the ORed line");
        }
    }
}

void test_rendering(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0xFF); // Tile 0, row 0: color index 1.
    bus.write8(0x8001, 0x00);
    bus.write8(0xFF47, 0xE4);
    bus.write8(0xFF40, 0x91); // LCD on, BG on, unsigned tile data.
    bus.tick(154U * 456U);
    const auto frame = bus.frame_rgba();
    check(frame.size() == 160U * 144U * 4U, "frame has fixed RGBA8 size");
    check(frame[0] == 170 && frame[1] == 170 && frame[2] == 170 &&
              frame[3] == 255,
          "tile bitplanes and BGP render deterministic RGBA pixels");
    check(frame[4] == 170, "tile bit 7 is the leftmost pixel");
}

void test_dmg_palette_changes_during_pixel_output() {
    steamgb::Ppu ppu;
    ppu.cpu_write_vram(0x8010, 0xFF); // Sprite row is color 1.
    ppu.cpu_write_oam(0xFE00, 16);    // Y=0.
    ppu.cpu_write_oam(0xFE01, 16);    // X=8, with an 11-dot fetch stall.
    ppu.cpu_write_oam(0xFE02, 1);
    (void)ppu.write_register(0xFF40, 0x93);
    (void)ppu.write_register(0xFF48, 0x04);

    (void)ppu.tick(4); // Line 0, dot 0 after the post-boot VBlank handoff.
    (void)ppu.write_register(0xFF47, 0x00);
    (void)ppu.tick(100);
    (void)ppu.cpu_write_register(0xFF47, 0x03); // x=6 becomes black.
    (void)ppu.tick(1);
    (void)ppu.cpu_write_register(0xFF47, 0x01); // x=7 samples $03 | $01.
    check(ppu.read_register(0xFF47) == 0x01,
          "BGP readback is independent of the LCD's one-column overlap");
    (void)ppu.tick(9);
    (void)ppu.cpu_write_register(0xFF48, 0x0C); // During the OBJ fetch stall.
    (void)ppu.tick(5);
    (void)ppu.cpu_write_register(0xFF48, 0x04); // Between sprite pixels x=9 and x=10.
    (void)ppu.tick(144U * 456U - 115U);

    const auto frame = ppu.frame_rgba();
    check(frame[5U * 4U] == 255 && frame[6U * 4U] == 0 &&
              frame[7U * 4U] == 0 && frame[16U * 4U] == 170,
          "BGP changes shade only the columns emitted after each write");
    check(frame[8U * 4U] == 0 && frame[9U * 4U] == 0 && frame[10U * 4U] == 170,
          "OBJ fetch pauses palette sampling before the first sprite column");
}

void test_dmg_background_gate_during_pixel_output() {
    steamgb::Ppu ppu;
    ppu.cpu_write_vram(0x8000, 0xFF);
    (void)ppu.write_register(0xFF47, 0x0C);
    (void)ppu.tick(4 + 100);
    (void)ppu.cpu_write_register(0xFF40, 0x90);
    (void)ppu.tick(144 * 456 - 100);
    const auto frame = ppu.frame_rgba();
    check(frame[5 * 4] == 0 && frame[6 * 4] == 0 && frame[7 * 4] == 255,
          "LCDC.0 changes the background after the one-column output overlap");
}

void test_dmg_background_fetch_stages() {
    steamgb::Ppu ppu;
    ppu.cpu_write_vram(0x8000, 0xFF); // Tile 0, row 0: low bitplane.
    ppu.cpu_write_vram(0x8003, 0xFF); // Tile 0, row 1: high bitplane.
    ppu.cpu_write_vram(0x8012, 0xFF); // Tile 1, row 1: low bitplane.
    ppu.cpu_write_vram(0x9C22, 1);    // High map, row 1, column 2.
    ppu.cpu_write_oam(0xFE00, 16);
    ppu.cpu_write_oam(0xFE01, 1);      // Offscreen-left OBJ with a 10-dot stall.
    ppu.cpu_write_oam(0xFE02, 2);      // The OBJ is transparent.
    (void)ppu.write_register(0xFF40, 0x93);
    (void)ppu.write_register(0xFF47, 0xE4);
    (void)ppu.tick(4 + 90);            // Between the first tile's bitplane reads.
    (void)ppu.write_register(0xFF42, 9);
    (void)ppu.tick(10);                // Past the unstalled second map read at 95.
    (void)ppu.write_register(0xFF40, 0x9B);
    (void)ppu.write_register(0xFF43, 15); // Select the next coarse column; fine X is already set.
    (void)ppu.tick(144U * 456U - 100U);

    const auto frame = ppu.frame_rgba();
    check(frame[0] == 0 && frame[7U * 4U] == 0,
          "a mid-fetch SCY write mixes rows from separate BG bitplane reads");
    check(frame[8U * 4U] == 170 && frame[15U * 4U] == 170,
          "the OBJ-delayed BG map read sees live LCDC, coarse SCX and coarse SCY");
}

void test_cgb_background_fetch_attributes() {
    steamgb::Ppu ppu(steamgb::Model::cgb);
    ppu.cpu_write_vram(0x8000, 0xFF);
    ppu.write_cgb_register(0xFF4F, 1);
    ppu.cpu_write_vram(0x8001, 0xFF);
    ppu.cpu_write_vram(0x9C01, 0x09); // High map tile uses VRAM bank 1, palette 1.
    ppu.write_cgb_register(0xFF4F, 0);
    ppu.write_cgb_register(0xFF68, 0x82);
    ppu.write_cgb_register(0xFF69, 0x1F);
    ppu.write_cgb_register(0xFF69, 0);
    ppu.write_cgb_register(0xFF68, 0x8C);
    ppu.write_cgb_register(0xFF69, 0);
    ppu.write_cgb_register(0xFF69, 0x7C);
    (void)ppu.tick(4 + 90); // First map read is complete; the second is pending.
    (void)ppu.write_register(0xFF40, 0x99);
    (void)ppu.tick(144 * 456 - 90);
    const auto frame = ppu.frame_rgba();
    check(frame[0] == 255 && frame[1] == 0 && frame[2] == 0 &&
              frame[32] == 0 && frame[33] == 0 && frame[34] == 255,
          "CGB map, tile bank and palette are selected at the corresponding tile fetch");
}

void test_dmg_object_gate_during_pixel_output() {
    steamgb::Ppu ppu;
    ppu.cpu_write_vram(0x8010, 0xFF);
    ppu.cpu_write_oam(0xFE00, 16);
    ppu.cpu_write_oam(0xFE01, 8);
    ppu.cpu_write_oam(0xFE02, 1);
    (void)ppu.write_register(0xFF40, 0x93);
    (void)ppu.write_register(0xFF48, 0x0C);
    (void)ppu.tick(4 + 111); // Pixel 5 follows the sprite fetch stall.
    (void)ppu.cpu_write_register(0xFF40, 0x91);
    (void)ppu.tick(144 * 456 - 111);
    const auto frame = ppu.frame_rgba();
    check(frame[5 * 4] == 0 && frame[6 * 4] == 0 && frame[7 * 4] == 255,
          "LCDC.1 gates fetched sprite pixels after the DMG falling-edge overlap");
}

void test_dmg_object_size_at_scan_and_fetch() {
    steamgb::Ppu ppu;
    ppu.cpu_write_oam(0xFE00, 16);
    ppu.cpu_write_oam(0xFE01, 16);
    ppu.cpu_write_vram(0x8001, 0xFF); // Even tile: high plane only.
    ppu.cpu_write_vram(0x8010, 0xFF); // Odd tile: low plane only.
    (void)ppu.write_register(0xFF48, 0xE4);
    (void)ppu.write_register(0xFF40, 0x96); // Select 8x16 objects during scan.
    (void)ppu.tick(4 + 8 * 456 + 111);      // Row 8, after the odd tile's low read.
    (void)ppu.write_register(0xFF40, 0x92);  // The high read now uses the even tile.
    (void)ppu.tick(136 * 456 - 111);
    check(ppu.frame_rgba()[(8 * steamgb::Ppu::kWidth + 8) * 4] == 0,
          "OBJ_SIZE changes the tile address between bitplanes without undoing the OAM match");
}

void test_window_and_sprite_rendering(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    bus.write8(0x8000, 0x00); // BG tile 0 is color 0.
    bus.write8(0x8001, 0x00);
    bus.write8(0x8010, 0x00); // Tile 1 is color 2.
    bus.write8(0x8011, 0xFF);
    bus.write8(0x9C00, 1);
    bus.write8(0xFF47, 0xE4);
    bus.write8(0xFF4A, 0);
    bus.write8(0xFF4B, 7);
    bus.write8(0xFF40, 0xF1); // LCD, window, high map, unsigned tiles, BG.
    bus.tick(154U * 456U);
    check(bus.frame_rgba()[0] == 85, "window origin and window tile map render");

    bus.write8(0xFF40, 0);
    bus.write8(0x8010, 0xFF); // Sprite tile 1 is color 3.
    bus.write8(0x8011, 0xFF);
    bus.write8(0xFE00, 16); // Top of line 0.
    bus.write8(0xFE01, 8);  // Left edge of screen.
    bus.write8(0xFE02, 1);
    bus.write8(0xFE03, 0);
    bus.write8(0xFF48, 0xE4);
    bus.write8(0xFF40, 0x93); // LCD, objects, unsigned tiles, BG.
    bus.tick(154U * 456U);
    check(bus.frame_rgba()[0] == 0 && bus.frame_rgba()[3] == 255,
          "opaque sprite pixel renders with the object palette");
    check(bus.frame_rgba()[32U * 4U] == 255,
          "sprite does not cover the pixel immediately beyond its right edge");
}

void test_obj_mode3_penalties(steamgb::Cartridge& cartridge) {
    steamgb::MemoryBus bus(cartridge);
    bus.write8(0xFF40, 0);
    bus.write8(0xFE00, 16);
    bus.write8(0xFE01, 8);
    bus.write8(0xFE04, 16);
    bus.write8(0xFE05, 10);
    bus.write8(0xFE08, 16);
    bus.write8(0xFE09, 0);
    bus.write8(0xFE0C, 16);
    bus.write8(0xFE0D, 0);
    bus.write8(0xFF40, 0x93); // LCD, objects, unsigned tiles, BG.

    bus.tick(77);
    check((bus.read8(0xFF41) & 3U) == 0U,
          "OBJ mode-3 schedule remains in startup mode before dot 80");
    bus.tick(1);
    check((bus.read8(0xFF41) & 3U) == 3U,
          "OBJ penalty begins after OAM search");
    bus.tick(205);
    check((bus.read8(0xFF41) & 3U) == 3U,
          "same-tile sprites share fetch alignment; X=0 pays it once");
    bus.tick(1);
    check((bus.read8(0xFF41) & 3U) == 0U,
          "two sprite groups extend mode 3 by 34 dots total");
}

void test_oam_mode2_to_mode3_write_window() {
    const auto attempted_write = [](std::uint16_t start_dot, bool with_context) {
        steamgb::Ppu ppu;
        ppu.cpu_write_oam(0xFE00, 0x11); // Initialize in post-boot mode 1.
        (void)ppu.tick(4);               // Mode 2, dot 0.
        (void)ppu.tick(start_dot);
        const auto context = ppu.begin_cpu_oam_write();
        (void)ppu.tick(3); // MemoryBus reaches its T4F write-strobe event.
        if (with_context) {
            ppu.cpu_write_oam(0xFE00, 0xA5, context);
        } else {
            ppu.cpu_write_oam(0xFE00, 0xA5);
        }
        (void)ppu.tick(1);
        (void)ppu.write_register(0xFF40, 0);
        return ppu.cpu_read_oam(0xFE00);
    };

    check(attempted_write(75, true) == 0x11,
          "OAM writes before the mode-edge strobe overlap stay blocked");
    check(attempted_write(76, true) == 0xA5,
          "OAM write strobe overlapping the mode-edge permit lands");
    check(attempted_write(77, true) == 0x11,
          "OAM writes after the mode-edge permit stay blocked");
    check(attempted_write(76, false) == 0x11,
          "ordinary OAM writes retain mode locks without strobe context");
}

void test_last_vblank_line_ly() {
    steamgb::Ppu ppu;
    (void)ppu.tick(4 + 153 * 456);
    (void)ppu.write_register(0xFF45, 153);
    (void)ppu.tick(3);
    check(ppu.ly() == 153 && (ppu.read_register(0xFF41) & 7U) == 5U,
          "LY and coincidence report line 153 for its first four dots");
    (void)ppu.tick(1);
    check(ppu.ly() == 0 && (ppu.read_register(0xFF41) & 7U) == 1U,
          "LY resets before VBlank ends and clears the old coincidence");
    (void)ppu.tick(452);
    check(ppu.ly() == 0 && ppu.mode() == 2,
          "visible line zero starts only after the remaining VBlank dots");
}

void test_window_fetch_penalty() {
    steamgb::Ppu ppu;
    (void)ppu.write_register(0xFF40, 0);
    (void)ppu.write_register(0xFF4A, 0);
    (void)ppu.write_register(0xFF4B, 7);
    (void)ppu.write_register(0xFF40, 0xB1);
    (void)ppu.tick(255);
    check(ppu.mode() == 3, "initial window fetch extends mode 3");
    (void)ppu.tick(1);
    check(ppu.mode() == 0, "HBlank begins after the six-dot window fetch stall");
}

void test_dmg_live_window_fetches() {
    steamgb::Ppu ppu;
    (void)ppu.write_register(0xFF40, 0);
    (void)ppu.write_register(0xFF47, 0xE4);
    (void)ppu.write_register(0xFF4B, 7);
    ppu.cpu_write_vram(0x8000, 0xFF); // BG and low window map: color 1.
    ppu.cpu_write_vram(0x8011, 0xFF); // High window map, row 0: color 2.
    ppu.cpu_write_vram(0x8012, 0xFF); // High window map, row 1: color 3.
    ppu.cpu_write_vram(0x8013, 0xFF);
    for (std::uint16_t column = 0; column < 32; ++column) {
        ppu.cpu_write_vram(0x9C00 + column, 1);
    }
    (void)ppu.write_register(0xFF40, 0xF1);
    (void)ppu.tick(98); // Dot 100: first window map entry was already fetched.
    (void)ppu.write_register(0xFF40, 0xB1);
    (void)ppu.tick(8);
    (void)ppu.write_register(0xFF40, 0xF1);
    (void)ppu.tick(7);
    (void)ppu.write_register(0xFF40, 0xD1); // Return to BG on the next tile.
    (void)ppu.write_register(0xFF4B, 47);   // Let the window restart at x=40.
    (void)ppu.tick(10);
    (void)ppu.write_register(0xFF40, 0xF1);
    (void)ppu.tick(456 * 144 - 125);

    const auto frame = ppu.frame_rgba();
    check(frame[0] == 85 && frame[8 * 4] == 170 && frame[16 * 4] == 85,
          "window tiles retain the map selection at their individual fetches");
    check(frame[32 * 4] == 170 && frame[40 * 4] == 0,
          "LCDC.5 resumes BG fetches and a later WX match starts the next window row");
}

void test_apu_bus(steamgb::MemoryBus& bus) {
    check(bus.read8(0xFF26) == 0xF1,
          "fresh bus exposes the documented post-boot NR52 channel state");
    bus.write8(0xFF26, 0);
    check(bus.read8(0xFF26) == 0x70,
          "APU power-off clears the channel status bits");
    bus.write8(0xFF26, 0x80);
    bus.write8(0xFF24, 0x77);
    check(bus.read8(0xFF26) == 0xF0, "APU NR52 reads through MemoryBus");
    check(bus.read8(0xFF24) == 0x77, "APU volume register reads through MemoryBus");
    (void)bus.take_audio_samples();
    bus.tick(1024);
    const auto samples = bus.take_audio_samples();
    check(samples.size() >= 11 && samples.size() <= 12,
          "MemoryBus tick advances APU sample generation");
    check(bus.take_audio_samples().empty(), "audio sample drain removes accumulated PCM");
}

void test_dma(steamgb::MemoryBus& bus) {
    bus.write8(0xFF40, 0);
    for (std::uint16_t i = 0; i < 0xA0; ++i) {
        bus.write8(static_cast<std::uint16_t>(0xC000U + i),
                   static_cast<std::uint8_t>(i ^ 0x5AU));
    }
    bus.write8(0xFF46, 0xC0);
    check(bus.read8(0xC000) == 0x5A,
          "CPU bus remains available during the fresh DMA startup delay");
    bus.tick(8);
    check(bus.read8(0xC000) == 0xFF, "CPU external bus is restricted during OAM DMA");
    bus.write8(0xFF80, 0x39);
    check(bus.read8(0xFF80) == 0x39, "HRAM remains accessible during OAM DMA");
    bus.tick(640);
    check(bus.read8(0xFE00) == 0x5A && bus.read8(0xFE9F) == 0xC5,
          "OAM DMA copies 160 sequential bytes in 640 T-cycles");
}

} // namespace

int main() {
    steamgb::Cartridge cartridge;
    const auto path = make_rom();
    std::string error;
    if (!steamgb::Cartridge::load(path, cartridge, error)) {
        std::cerr << "Could not load test cartridge: " << error << '\n';
        std::filesystem::remove(path);
        return 1;
    }
    std::filesystem::remove(path);
    test_mode1_stat_source_can_be_enabled_during_vblank(cartridge);
    test_stat_irq_blocking_two_rounds(cartridge);
    steamgb::MemoryBus apu_bus(cartridge);
    test_apu_bus(apu_bus);
    steamgb::MemoryBus bus(cartridge);
    test_modes_and_access(bus);
    test_stat_read_windows();
    test_last_vblank_line_ly();
    test_window_fetch_penalty();
    test_dmg_live_window_fetches();
    test_lcd_on_cpu_write_phase();
    test_oam_lock_at_visible_line_boundary();
    test_scx_hblank_timing(bus);
    test_stat_and_vblank(bus);
    test_dmg_mode2_interrupt_pulse(cartridge);
    test_dmg_mode2_interrupt_dispatch(cartridge);
    test_rendering(bus);
    test_dmg_palette_changes_during_pixel_output();
    test_dmg_background_fetch_stages();
    test_cgb_background_fetch_attributes();
    test_dmg_background_gate_during_pixel_output();
    test_dmg_object_gate_during_pixel_output();
    test_dmg_object_size_at_scan_and_fetch();
    test_window_and_sprite_rendering(bus);
    test_obj_mode3_penalties(cartridge);
    test_oam_mode2_to_mode3_write_window();
    test_dma(bus);
    return failures == 0 ? 0 : 1;
}
