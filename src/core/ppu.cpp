#include "steamgb/ppu.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace steamgb {
namespace {

constexpr std::uint8_t kVblankRequest = 0x01;
constexpr std::uint8_t kStatRequest = 0x02;
constexpr std::array<std::uint8_t, 4> kShadeValues{255, 170, 85, 0};
constexpr std::array<std::uint8_t, 8> kDmgBootRegisteredMark{
    0x3C, 0x42, 0xB9, 0xA5, 0xB9, 0xA5, 0x42, 0x3C
};

// AVAP occurs about 1.5 dots before the coarse Mode 3 transition below.
// The DMG LCD's first visible pixel clock follows AVAP by about 16 dots.
// https://ajoneil.github.io/dmg-timing-spec/bg-pipeline/pixel-clock.html
constexpr std::uint16_t kDmgOutputDelay = 15;

// The six-dot startup fetch feeds the offscreen pixels. The second fetch
// begins about 4.5 dots after the coarse Mode 3 boundary. In the dot model
// the read stage includes the write-phase offset: the CPU supplies writes
// at T4F, after the real CUPA latch has already seen the new bus value.
// https://ajoneil.github.io/dmg-timing-spec/bg-pipeline/startup-fine-scroll.html
constexpr std::uint16_t kDmgFirstVisibleTileReadDelay = 7;

constexpr std::uint16_t kWindowStartupDots = 6;

std::size_t tile_row_offset(
    std::uint8_t tile, bool unsigned_tiles, std::uint8_t row
) noexcept {
    const auto tile_offset = unsigned_tiles
        ? tile * 16
        : 0x1000 + static_cast<std::int8_t>(tile) * 16;
    return static_cast<std::size_t>(tile_offset) + row * 2U;
}

} // namespace

Ppu::Ppu(Model model, bool cgb_compatibility_mode) noexcept
    : model_(model),
      cgb_compatibility_mode_(model == Model::cgb && cgb_compatibility_mode) {
    // Pan Docs docs/reference/pandocs/Power_Up_Sequence.md, lines 302-313:
    // LCDC=91, STAT=85, LY/LYC/SCY/SCX/WY/WX=00, BGP=FC. OBP0/OBP1
    // are not initialized by the DMG boot ROM; use FF deterministically.
    // STAT=85 with LY=0 represents the short line-153 hand-off interval after
    // LY's early reset. The exact boot-ROM hand-off dot varies; four remaining
    // dots is a deterministic approximation before ordinary line-0 mode 2.
    dot_ = 452;
    if (model_ == Model::dmg) {
        // The DMG boot ROM leaves the registered-mark tile at 0x8190 in
        // VRAM. It uses only the low bitplane (color 1).
        for (std::size_t row = 0; row < kDmgBootRegisteredMark.size(); ++row) {
            vram_[0][0x190 + row * 2] = kDmgBootRegisteredMark[row];
        }
    }
    bg_palette_data_.fill(0xFF);
    obj_palette_data_.fill(0xFF);
    if (cgb_compatibility_mode_) {
        // Default CGB boot-ROM colorization for unrecognized monochrome games.
        // Cartridge-selected and user-selected palette overrides are not modeled.
        constexpr std::array<std::uint16_t, 4> bg{0x7FFF, 0x1BEF, 0x6180, 0};
        constexpr std::array<std::uint16_t, 4> obj{0x7FFF, 0x421F, 0x1CF2, 0};
        for (std::size_t i = 0; i < bg.size(); ++i) {
            bg_palette_data_[i * 2] = static_cast<std::uint8_t>(bg[i]);
            bg_palette_data_[i * 2 + 1] = static_cast<std::uint8_t>(bg[i] >> 8);
            for (std::size_t palette = 0; palette < 2; ++palette) {
                const auto offset = palette * 8 + i * 2;
                obj_palette_data_[offset] = static_cast<std::uint8_t>(obj[i]);
                obj_palette_data_[offset + 1] = static_cast<std::uint8_t>(obj[i] >> 8);
            }
        }
    }
    clear_frame(frame_);
    clear_frame(working_frame_);
}

void Ppu::cpu_oam_bus_access(OamAccess access) noexcept {
    if (model_ != Model::dmg || !lcd_enabled() || mode_ != kStatMode2 ||
        ly_ >= kHeight) {
        return;
    }
    const auto row = static_cast<std::uint8_t>(
        std::min<std::uint16_t>(dot_ / 4U, 19U));
    switch (access) {
    case OamAccess::none:
        break;
    case OamAccess::read:
        corrupt_oam_read(row);
        break;
    case OamAccess::write:
        corrupt_oam_write(row);
        break;
    case OamAccess::read_write:
        corrupt_oam_read_write(row);
        break;
    }
}

void Ppu::corrupt_oam_write(std::uint8_t row) noexcept {
    if (row == 0 || row >= 20) {
        return;
    }
    const auto word = [this](std::uint8_t row_index,
                             std::uint8_t word_index) noexcept {
        const auto offset = static_cast<std::size_t>(row_index) * 8U +
                            static_cast<std::size_t>(word_index) * 2U;
        return static_cast<std::uint16_t>(
            oam_[offset] |
            (static_cast<std::uint16_t>(oam_[offset + 1U]) << 8U));
    };
    const auto put_word = [this](std::uint8_t row_index,
                                 std::uint8_t word_index,
                                 std::uint16_t value) noexcept {
        const auto offset = static_cast<std::size_t>(row_index) * 8U +
                            static_cast<std::size_t>(word_index) * 2U;
        oam_[offset] = static_cast<std::uint8_t>(value);
        oam_[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
    };

    const auto previous = static_cast<std::uint8_t>(row - 1U);
    const auto a = word(row, 0);
    const auto b = word(previous, 0);
    const auto c = word(previous, 2);
    put_word(row, 0, static_cast<std::uint16_t>(((a ^ c) & (b ^ c)) ^ c));
    for (std::uint8_t index = 1; index < 4; ++index) {
        put_word(row, index, word(previous, index));
    }
}

void Ppu::corrupt_oam_read(std::uint8_t row) noexcept {
    if (row == 0 || row >= 20) {
        return;
    }
    const auto word = [this](std::uint8_t row_index,
                             std::uint8_t word_index) noexcept {
        const auto offset = static_cast<std::size_t>(row_index) * 8U +
                            static_cast<std::size_t>(word_index) * 2U;
        return static_cast<std::uint16_t>(
            oam_[offset] |
            (static_cast<std::uint16_t>(oam_[offset + 1U]) << 8U));
    };
    const auto put_word = [this](std::uint8_t row_index,
                                 std::uint8_t word_index,
                                 std::uint16_t value) noexcept {
        const auto offset = static_cast<std::size_t>(row_index) * 8U +
                            static_cast<std::size_t>(word_index) * 2U;
        oam_[offset] = static_cast<std::uint8_t>(value);
        oam_[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
    };

    const auto previous = static_cast<std::uint8_t>(row - 1U);
    const auto a = word(row, 0);
    const auto b = word(previous, 0);
    const auto c = word(previous, 2);
    put_word(row, 0, static_cast<std::uint16_t>(b | (a & c)));
    for (std::uint8_t index = 1; index < 4; ++index) {
        put_word(row, index, word(previous, index));
    }
}

void Ppu::corrupt_oam_read_write(std::uint8_t row) noexcept {
    if (row < 4 || row >= 19) {
        corrupt_oam_read(row);
        return;
    }

    const auto word = [this](std::uint8_t row_index,
                             std::uint8_t word_index) noexcept {
        const auto offset = static_cast<std::size_t>(row_index) * 8U +
                            static_cast<std::size_t>(word_index) * 2U;
        return static_cast<std::uint16_t>(
            oam_[offset] |
            (static_cast<std::uint16_t>(oam_[offset + 1U]) << 8U));
    };
    const auto put_word = [this](std::uint8_t row_index,
                                 std::uint8_t word_index,
                                 std::uint16_t value) noexcept {
        const auto offset = static_cast<std::size_t>(row_index) * 8U +
                            static_cast<std::size_t>(word_index) * 2U;
        oam_[offset] = static_cast<std::uint8_t>(value);
        oam_[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
    };
    const auto previous = static_cast<std::uint8_t>(row - 1U);
    const auto two_before = static_cast<std::uint8_t>(row - 2U);
    const auto a = word(two_before, 0);
    const auto b = word(previous, 0);
    const auto c = word(row, 0);
    const auto d = word(previous, 2);
    put_word(previous, 0, static_cast<std::uint16_t>(
        (b & (a | c | d)) | (a & c & d)));

    std::array<std::uint8_t, 8> previous_row{};
    std::copy_n(oam_.begin() + static_cast<std::ptrdiff_t>(previous) * 8,
                previous_row.size(), previous_row.begin());
    for (const auto destination : {row, two_before}) {
        std::copy(previous_row.begin(), previous_row.end(),
                  oam_.begin() + static_cast<std::ptrdiff_t>(destination) * 8);
    }
    corrupt_oam_read(row);
}

std::uint8_t Ppu::read_register(std::uint16_t address) const noexcept {
    switch (address) {
    case 0xFF40: return registers_[0];
    case 0xFF41: return stat_value();
    case 0xFF42: return registers_[2];
    case 0xFF43: return registers_[3];
    case 0xFF44: return ly();
    case 0xFF45: return registers_[4];
    case 0xFF47: return bgp_;
    case 0xFF48: return obp0_;
    case 0xFF49: return obp1_;
    case 0xFF4A: return wy_;
    case 0xFF4B: return wx_;
    default: return 0xFF;
    }
}

Ppu::StatusReadContext Ppu::begin_status_read() const noexcept {
    StatusReadContext context;
    context.dot_ = dot_;
    context.mode3_end_ = mode3_end_;
    context.mode_ = mode();
    context.ly_ = ly();
    context.coincidence_ = coincidence_;
    context.lcd_enabled_ = lcd_enabled();
    return context;
}

std::uint8_t Ppu::read_status(
    const StatusReadContext& context
) const noexcept {
    auto value = stat_value();
    const auto sampled_mode = mode();
    if (!context.lcd_enabled_ || !lcd_enabled() ||
        context.mode_ == sampled_mode) {
        return value;
    }

    bool latch_pre_transition = true;
    if (context.mode_ == kStatMode3 && sampled_mode == kStatMode0) {
        // mode3_end_ is the PPU-visible XYMU edge. WODU leads its ALET-grid
        // capture by one dot and is phased +0.556 within that dot: a delta of
        // 3 gives WODU at +2.556 (POST), while delta 4 gives +3.556 (PRE).
        const auto dots_to_mode0 =
            static_cast<std::uint16_t>(context.mode3_end_ - context.dot_);
        latch_pre_transition = dots_to_mode0 == 4U;
    }

    if (latch_pre_transition) {
        value = static_cast<std::uint8_t>(
            (value & 0xFCU) | (context.mode_ & 0x03U)
        );
    }
    // On a LY boundary, a newly asserted coincidence bit remains PRE through
    // the NOT_IF1 read window. A deasserting comparison has settled by
    // data_phase and reads POST (the LYC stale-read test verifies this edge).
    if (context.lcd_enabled_ && lcd_enabled() &&
        context.ly_ != ly() && !context.coincidence_ && coincidence_) {
        value = static_cast<std::uint8_t>(
            value & ~0x04U
        );
    }
    return value;
}

std::uint8_t Ppu::cpu_write_register(
    std::uint16_t address,
    std::uint8_t value
) noexcept {
    const bool was_enabled = lcd_enabled();
    const auto requests = write_register(address, value);
    if (address == 0xFF40U && !was_enabled && lcd_enabled()) {
        // CUPA rises at T3; the CPU bus callback is after three T advances at
        // T4F. Carry the one elapsed dot into LCD-on's first-line phase.
        ++dot_;
    }
    return requests;
}

std::uint8_t Ppu::write_register(
    std::uint16_t address,
    std::uint8_t value
) noexcept {
    std::uint8_t requests = 0;
    switch (address) {
    case 0xFF40: {
        const bool was_enabled = lcd_enabled();
        const auto old_lcdc = registers_[0];
        const bool bg_was_enabled = (old_lcdc & 1U) != 0;
        const bool obj_was_enabled = (old_lcdc & 2U) != 0;
        if (uses_dmg_palettes() && dmg_window_active_ && (value & 0x20U) == 0) {
            dmg_window_active_ = false;
            ++window_line_;
        }
        registers_[0] = value;
        if (model_ == Model::dmg && mode_ == kStatMode3 &&
            (old_lcdc & 0x20U) == 0 && (value & 0x20U) != 0 &&
            dmg_window_pending_dot_ != 0 && dot_ <= dmg_window_pending_dot_ + 1) {
            // The captured WX match can outlive its comparator dot. If the
            // LCDC.5 latch releases the trigger during that pulse, restart
            // from the current pixel rather than waiting for a new match.
            start_dmg_window(dmg_window_pending_x_, dot_ - dmg_window_pending_dot_);
        }
        const bool now_enabled = lcd_enabled();
        dmg_obj_off_overlap_ = model_ == Model::dmg && mode_ == kStatMode3 &&
            obj_was_enabled && (value & 2U) == 0 && dmg_output_x_ != 0 &&
            dot_ + 1 == dmg_output_dot_;
        if (model_ == Model::dmg && mode_ == kStatMode3 && obj_was_enabled &&
            (value & 2U) == 0 && dmg_sprite_fetch_index_ < dmg_sprite_count_) {
            const auto& sprite = dmg_sprites_[dmg_sprite_fetch_index_];
            if (sprite.match_dot <= dot_ && dot_ < sprite.match_dot + sprite.stall) {
                // LCDC.1 can release the pixel clock even after the sprite
                // fetch request has been captured.
                release_dmg_obj_stall(sprite.match_dot + sprite.stall - dot_ - 1, dot_ + 1);
                if (dot_ < sprite.fetch_dot) {
                    ++dmg_sprite_fetch_index_;
                }
            }
        }
        const bool bg_now_enabled = (value & 1U) != 0;
        // In a running LCD pixel stream, the adjacent clock can still see
        // the old DMG plane gate. The first visible clock has no overlap.
        // https://ajoneil.github.io/dmg-timing-spec/lcd-output.html
        if (model_ == Model::dmg && mode_ == kStatMode3 && dmg_output_x_ != 0 &&
            bg_was_enabled != bg_now_enabled && dot_ + 1 == dmg_output_dot_) {
            dmg_bg_output_enabled_ = bg_was_enabled;
        } else {
            dmg_bg_output_enabled_ = bg_now_enabled;
        }
        if (was_enabled && !now_enabled) {
            ly_ = 0;
            dot_ = 0;
            mode_ = kStatMode0;
            boot_handoff_vblank_ = false;
            window_line_ = 0;
            window_y_triggered_ = false;
            dmg_window_active_ = false;
            clear_frame(frame_);
            clear_frame(working_frame_);
            frame_ready_ = false;
        } else if (!was_enabled && now_enabled) {
            ly_ = 0;
            // The LCDC write lands two dots into the PPU's startup phase.
            // The first visible line begins in mode 0, then proceeds directly
            // to mode 3 without an OAM-search interval.
            dot_ = 2;
            // DMG's first line after LCD enable starts in mode 0, then
            // transitions directly to mode 3 at dot 80 (no mode 2 scan).
            mode_ = kStatMode0;
            boot_handoff_vblank_ = false;
            window_line_ = 0;
            window_y_triggered_ = wy_ == 0 &&
                (model_ != Model::dmg || (value & 0x20U) != 0);
            coincidence_ = ly_ == registers_[4];
            dmg_output_x_ = 0;
            bgp_write_x_ = kWidth;
        }
        requests |= update_stat_line();
        break;
    }
    case 0xFF41:
        registers_[1] = value & 0x78U;
        requests |= update_stat_line();
        break;
    case 0xFF42:
    case 0xFF43:
        registers_[address - 0xFF40U] = value;
        break;
    case 0xFF44:
        break;
    case 0xFF45:
        registers_[4] = value;
        if (lcd_enabled()) {
            coincidence_ = ly() == registers_[4];
            requests |= update_stat_line();
        }
        break;
    case 0xFF47:
        bgp_output_ = value;
        if (model_ == Model::dmg) {
            // A repeated BGP write after a visible clock can leave old bits
            // set at the next LCD edge. The overlap is confined to the write
            // dot, so a stalled pixel clock does not carry it forward.
            // https://ajoneil.github.io/dmg-timing-spec/registers/palette-latches.html
            if (bgp_write_x_ < dmg_output_x_ && dmg_output_x_ < kWidth &&
                dot_ + 1 == dmg_output_dot_) {
                bgp_output_ |= bgp_;
            }
            bgp_write_x_ = dmg_output_x_;
        }
        bgp_ = value;
        break;
    case 0xFF48: obp0_ = value; break;
    case 0xFF49: obp1_ = value; break;
    case 0xFF4A: wy_ = value; break;
    case 0xFF4B: wx_ = value; break;
    default: break;
    }
    return requests;
}

std::uint8_t Ppu::read_cgb_register(std::uint16_t address) const noexcept {
    if (model_ != Model::cgb) {
        return 0xFF;
    }
    switch (address) {
    case 0xFF4F: return static_cast<std::uint8_t>(0xFEU | vram_bank_);
    case 0xFF68: return static_cast<std::uint8_t>(0x40U | bg_palette_index_);
    case 0xFF69:
        if (lcd_enabled() && mode_ == kStatMode3) return 0xFF;
        return bg_palette_data_[bg_palette_index_ & 0x3FU];
    case 0xFF6A: return static_cast<std::uint8_t>(0x40U | obj_palette_index_);
    case 0xFF6B:
        if (lcd_enabled() && mode_ == kStatMode3) return 0xFF;
        return obj_palette_data_[obj_palette_index_ & 0x3FU];
    case 0xFF6C: return static_cast<std::uint8_t>(0xFEU | obj_priority_mode_);
    default: return 0xFF;
    }
}

void Ppu::write_cgb_register(std::uint16_t address, std::uint8_t value) noexcept {
    if (model_ != Model::cgb) {
        return;
    }
    switch (address) {
    case 0xFF4F:
        vram_bank_ = value & 1U;
        break;
    case 0xFF68:
        bg_palette_index_ = value & 0xBFU;
        break;
    case 0xFF69:
        if (!lcd_enabled() || mode_ != kStatMode3) {
            bg_palette_data_[bg_palette_index_ & 0x3FU] = value;
            if ((bg_palette_index_ & 0x80U) != 0) {
                bg_palette_index_ = static_cast<std::uint8_t>(
                    0x80U | ((bg_palette_index_ + 1U) & 0x3FU)
                );
            }
        }
        break;
    case 0xFF6A:
        obj_palette_index_ = value & 0xBFU;
        break;
    case 0xFF6B:
        if (!lcd_enabled() || mode_ != kStatMode3) {
            obj_palette_data_[obj_palette_index_ & 0x3FU] = value;
            if ((obj_palette_index_ & 0x80U) != 0) {
                obj_palette_index_ = static_cast<std::uint8_t>(
                    0x80U | ((obj_palette_index_ + 1U) & 0x3FU)
                );
            }
        }
        break;
    case 0xFF6C:
        obj_priority_mode_ = value & 1U;
        break;
    default:
        break;
    }
}

std::uint8_t Ppu::tick(std::uint32_t t_cycles) noexcept {
    std::uint8_t requests = 0;
    for (std::uint32_t cycle = 0; cycle < t_cycles; ++cycle) {
        if (!lcd_enabled()) {
            continue;
        }
        ++dot_;
        if (ly_ == 153 && dot_ == 4) {
            coincidence_ = registers_[4] == 0;
        }
        if (boot_handoff_vblank_) {
            if (dot_ >= kDotsPerLine) {
                dot_ = 0;
                boot_handoff_vblank_ = false;
                set_mode(kStatMode2, requests);
            } else {
                requests |= update_stat_line();
            }
            continue;
        }
        if (model_ == Model::dmg && mode_ == kStatMode2 && (dot_ & 1U) == 0) {
            select_sprite(dmg_sprites_, dmg_sprite_count_, dot_ / 2 - 1);
        }
        if (ly_ < kHeight && dot_ == kMode2Dots) {
            if (model_ == Model::dmg && mode_ == kStatMode0) {
                // Retain the coarse first-line OBJ schedule used on LCD
                // startup, where there is no CPU-visible Mode 2 interval.
                dmg_sprite_count_ = 0;
                for (std::uint8_t index = 0; index < 40; ++index) {
                    select_sprite(dmg_sprites_, dmg_sprite_count_, index);
                }
            }
            set_mode(kStatMode3, requests);
        }
        // On DMG the fine-scroll comparator starts when the first tile
        // reaches the shifter, several dots after STAT reports Mode 3.
        // https://ajoneil.github.io/dmg-timing-spec/bg-pipeline/startup-fine-scroll.html
        constexpr auto kDmgFineScrollDot = kMode2Dots + 5;
        if (ly_ < kHeight && dot_ == (model_ == Model::dmg ? kDmgFineScrollDot : kMode2Dots)) {
            // Fine SCX scrolling discards up to seven pixels at the start of
            // the line, extending mode 3 by the same number of dots. Each
            // selected OBJ can also stall the fetcher (Pan Docs, Rendering).
            const auto fine_scroll = registers_[3] & 0x07U;
            if (uses_dmg_palettes()) {
                dmg_obj_stall_.fill(0);
                dmg_output_dot_ = kMode2Dots + kDmgOutputDelay + fine_scroll;
            }
            bg_fetch_.obj_stall.fill(0);
            bg_fetch_.left = -static_cast<int>(fine_scroll);
            bg_fetch_.fine_scroll = fine_scroll;
            bg_fetch_.stage = BgFetch::Stage::map;
            bg_fetch_.next_dot = kMode2Dots + kDmgFirstVisibleTileReadDelay;
            bg_fetch_.window_restart = false;
            dmg_window_active_ = false;
            dmg_window_x_ = 0;
            dmg_window_pending_dot_ = 0;
            dmg_window_stall_x_ = kWidth;
            mode3_end_ = static_cast<std::uint16_t>(
                kMode3End + fine_scroll + mode3_penalty());
            if (model_ == Model::dmg) {
                dmg_sprite_fetch_index_ = 0;
            }
            if (uses_dmg_palettes()) {
                // WX=0 can match once the first BG fetch completes, before SCX
                // gates the horizontal counter. The counter is seven pixels
                // ahead of the visible columns, and this comparator sample
                // precedes the corresponding LCD output by two more dots.
                dmg_window_match_dot_ = dmg_output_dot_ - fine_scroll - 9;
                dmg_output_dot_ += dmg_obj_stall_[0];
            }
        }
        if (model_ == Model::dmg && ly_ < kHeight) {
            if (mode_ == kStatMode3 && dot_ >= kDmgFineScrollDot) {
                fetch_dmg_sprite();
            }
            if ((dot_ & 3U) == 0 && ly_ == wy_ && (registers_[0] & 0x20U) != 0) {
                window_y_triggered_ = true;
            }
        }
        if (uses_dmg_palettes() && mode_ == kStatMode3 && dot_ == dmg_window_match_dot_) {
            tick_dmg_window();
        }
        if (mode_ == kStatMode3 && dot_ == bg_fetch_.next_dot) {
            fetch_bg();
        }
        if (uses_dmg_palettes() && ly_ < kHeight &&
            dmg_output_x_ < kWidth && dot_ == dmg_output_dot_) {
            sample_dmg_palettes();
        }
        if (mode_ == kStatMode3 && dot_ == mode3_end_) {
            render_scanline();
            if (uses_dmg_palettes() && dmg_window_active_) {
                dmg_window_active_ = false;
                ++window_line_;
            }
            set_mode(kStatMode0, requests);
        }

        // The extra mode-2 STAT pulse at VBlank precedes IF.0 by one
        // normal-speed M-cycle on CGB (Mooneye vblank_stat_intr-C).
        if (model_ == Model::cgb && ly_ == kHeight - 1 &&
            dot_ == kDotsPerLine - 4 && (registers_[1] & 0x20U) && !stat_line_) {
            requests |= kStatRequest;
        }
        if (dot_ >= kDotsPerLine) {
            dot_ = 0;
            ++ly_;
            coincidence_ = ly_ == registers_[4];
            if (ly_ == kHeight) {
                if (model_ == Model::dmg) {
                    window_y_triggered_ = false;
                }
                // DMG also requests STAT when the mode-2 interrupt source is
                // enabled as VBlank begins, even though STAT reports mode 1.
                // This edge is verified by the Mooneye vblank_stat_intr test.
                if (model_ == Model::dmg && (registers_[1] & 0x20U) != 0) {
                    requests |= kStatRequest;
                }
                set_mode(kStatMode1, requests);
                requests |= kVblankRequest;
                frame_ = working_frame_;
                frame_ready_ = true;
            } else if (ly_ >= 154) {
                ly_ = 0;
                // The coincidence flag follows the visible LY value, not the
                // temporary 154 reached before this frame wrap.
                coincidence_ = ly_ == registers_[4];
                window_line_ = 0;
                window_y_triggered_ = false;
                set_mode(kStatMode2, requests);
            } else if (ly_ < kHeight) {
                set_mode(kStatMode2, requests);
            }
            requests |= update_stat_line();
        } else {
            // LYC is continuously compared, including when LY changes.
            requests |= update_stat_line();
        }
    }
    return requests;
}

std::uint8_t Ppu::cpu_read_vram(std::uint16_t address) const noexcept {
    if (address < 0x8000U || address > 0x9FFFU ||
        (lcd_enabled() && (mode_ == kStatMode3 ||
            (model_ == Model::dmg && mode_ == kStatMode2 && dot_ == kMode2Dots - 1)))) {
        return 0xFF;
    }
    return vram_[vram_bank_][address - 0x8000U];
}

void Ppu::cpu_write_vram(std::uint16_t address, std::uint8_t value) noexcept {
    if (address >= 0x8000U && address <= 0x9FFFU &&
        (!lcd_enabled() || mode_ != kStatMode3)) {
        vram_[vram_bank_][address - 0x8000U] = value;
    }
}

std::uint8_t Ppu::cpu_read_oam(std::uint16_t address) const noexcept {
    if (address < 0xFE00U || address > 0xFE9FU ||
        cpu_oam_read_locked()) {
        return 0xFF;
    }
    return oam_[address - 0xFE00U];
}

void Ppu::cpu_write_oam(std::uint16_t address, std::uint8_t value) noexcept {
    if (address >= 0xFE00U && address <= 0xFE9FU &&
        (!lcd_enabled() || (mode_ != kStatMode2 && mode_ != kStatMode3))) {
        oam_[address - 0xFE00U] = value;
    }
}

Ppu::OamWriteContext Ppu::begin_cpu_oam_write() const noexcept {
    OamWriteContext context;
    context.dot_ = dot_;
    context.ly_ = ly_;
    context.mode_ = mode();
    context.lcd_enabled_ = lcd_enabled();
    return context;
}

void Ppu::cpu_write_oam(
    std::uint16_t address,
    std::uint8_t value,
    const OamWriteContext& context
) noexcept {
    if (address < 0xFE00U || address > 0xFE9FU) {
        return;
    }

    const bool mode_locked =
        lcd_enabled() && (mode_ == kStatMode2 || mode_ == kStatMode3);
    if (!mode_locked) {
        oam_[address - 0xFE00U] = value;
        return;
    }

    // STAT changes at the next M-cycle boundary, but the internal AVAP
    // edge is at T3 + 0.5 of the last scan M-cycle. Its brief AJUJ permit
    // must fall within CUPA [T3, mid-T4), not at the visible mode change.
    // https://ajoneil.github.io/dmg-timing-spec/cpu-visible-boundaries.html
    constexpr int avap_half_dot = (kMode2Dots - 4) * 2 + 5;
    const int strobe_start = context.dot_ * 2 + 4;
    const bool mode2_to_mode3_straddle =
        model_ == Model::dmg && context.lcd_enabled_ && context.mode_ == kStatMode2 &&
        context.ly_ == ly_ && dot_ == context.dot_ + 3 &&
        strobe_start <= avap_half_dot && avap_half_dot < strobe_start + 3;
    if (mode2_to_mode3_straddle) {
        oam_[address - 0xFE00U] = value;
    }
}

std::uint8_t Ppu::dma_read_vram(std::uint16_t address) const noexcept {
    if (address < 0x8000U || address > 0x9FFFU) {
        return 0xFF;
    }
    return vram_[vram_bank_][address - 0x8000U];
}

void Ppu::dma_write_vram(
    std::uint8_t bank,
    std::uint16_t address,
    std::uint8_t value
) noexcept {
    if (address >= 0x8000U && address <= 0x9FFFU && bank < vram_.size()) {
        vram_[bank][address - 0x8000U] = value;
    }
}

void Ppu::dma_write_oam(std::uint8_t offset, std::uint8_t value) noexcept {
    if (offset < oam_.size()) {
        oam_[offset] = value;
    }
}

std::span<const std::uint8_t> Ppu::frame_rgba() const noexcept {
    return frame_;
}

bool Ppu::consume_frame_ready() noexcept {
    const bool ready = frame_ready_;
    frame_ready_ = false;
    return ready;
}

bool Ppu::lcd_enabled() const noexcept {
    return (registers_[0] & 0x80U) != 0;
}

std::uint8_t Ppu::mode() const noexcept {
    return lcd_enabled() ? mode_ : kStatMode0;
}

std::uint8_t Ppu::ly() const noexcept {
    return ly_ == 153 && dot_ >= 4 ? 0 : ly_;
}

bool Ppu::in_hblank() const noexcept {
    return lcd_enabled() && ly_ < kHeight && mode_ == kStatMode0 &&
        dot_ >= mode3_end_;
}

std::uint8_t Ppu::stat_value() const noexcept {
    return static_cast<std::uint8_t>(
        0x80U | registers_[1] |
        (coincidence_ ? 0x04U : 0U) |
        mode()
    );
}

bool Ppu::cpu_oam_read_locked() const noexcept {
    if (!lcd_enabled()) {
        return false;
    }
    if (mode_ == kStatMode2 || mode_ == kStatMode3) {
        return true;
    }

    // The T3R CPU OAM sample can land on the last HBlank dot. The OAM scan
    // lock asserts at the incoming visible-line boundary, before STAT/LY's
    // dot-456 update is represented by this dot-stepped state.
    const bool next_line_visible =
        ly_ + 1U < kHeight || ly_ == 153U;
    return mode_ == kStatMode0 && next_line_visible &&
           dot_ == kDotsPerLine - 1U;
}

std::uint8_t Ppu::update_stat_line() noexcept {
    const auto stat = stat_value();
    // The DMG Mode 2 IRQ leg is the four-dot RUTU line-end pulse, gated
    // against VBlank. RUTU rises around T2, two dots before the integer
    // LY/STAT boundary used by this core. On exit from VBlank, only the
    // portion of that pulse after Mode 1 clears can request Mode 2.
    // https://ajoneil.github.io/dmg-timing-spec/stat-interrupts.html
    const auto current_mode = mode();
    const bool mode2_irq = model_ == Model::dmg
        ? ((current_mode == kStatMode2 && dot_ < 2) ||
           (current_mode == kStatMode0 && ly_ + 1U < kHeight &&
            dot_ >= kDotsPerLine - 2U))
        : current_mode == kStatMode2;
    // All enabled STAT sources share one wired-OR line. Keep the previous
    // level across mode/source changes so overlapping sources block a new
    // interrupt until every enabled condition has gone inactive.
    const bool line = (((stat & 0x08U) != 0) && current_mode == kStatMode0) ||
                      (((stat & 0x10U) != 0) && current_mode == kStatMode1) ||
                      (((stat & 0x20U) != 0) && mode2_irq) ||
                      (((stat & 0x40U) != 0) && (stat & 0x04U) != 0);
    const bool rising = line && !stat_line_;
    stat_line_ = line;
    return rising ? kStatRequest : 0;
}

void Ppu::select_sprite(
    ScanlineSprites& sprites, std::size_t& count, std::uint8_t index
) const noexcept {
    if (count == sprites.size()) {
        return;
    }
    const int height = (registers_[0] & 0x04U) != 0 ? 16 : 8;
    const auto base = static_cast<std::size_t>(index) * 4U;
    const int top = static_cast<int>(oam_[base]) - 16;
    if (static_cast<int>(ly_) >= top && static_cast<int>(ly_) < top + height) {
        sprites[count++] = Sprite{
            static_cast<int>(oam_[base + 1U]) - 8, top, oam_[base + 2U], oam_[base + 3U], index
        };
    }
}

std::uint16_t Ppu::mode3_penalty() noexcept {
    if (model_ == Model::cgb && (registers_[0] & 0x02U) == 0) {
        return 0;
    }

    ScanlineSprites cgb_sprites{};
    std::size_t cgb_count = 0;
    if (model_ == Model::cgb) {
        for (std::uint8_t index = 0; index < 40 && cgb_count < cgb_sprites.size(); ++index) {
            select_sprite(cgb_sprites, cgb_count, index);
        }
    }
    auto& selected = model_ == Model::dmg ? dmg_sprites_ : cgb_sprites;
    const auto selected_count = model_ == Model::dmg ? dmg_sprite_count_ : cgb_count;

    // OBJ fetches are scheduled left-to-right, with OAM index as the tie
    // breaker. Multiple objects in the same BG tile do not each pay the
    // background-fetch wait, but still pay the six-dot OBJ fetch cost.
    std::sort(
        selected.begin(),
        selected.begin() + static_cast<std::ptrdiff_t>(selected_count),
        [](const Sprite& left, const Sprite& right) {
            return left.x < right.x ||
                   (left.x == right.x && left.index < right.index);
        }
    );

    const int scx = registers_[3];
    int previous_tile = -1;
    std::uint16_t penalty = 0;
    for (std::size_t index = 0; index < selected_count; ++index) {
        auto& sprite = selected[index];
        const int oam_x = sprite.x + 8;
        if (oam_x >= 168) {
            continue;
        }
        const int tile_position = oam_x + scx;
        const int tile = tile_position / 8;
        int wait_dots = 0;
        if (tile != previous_tile) {
            // OAM X=0 costs 11 dots even though no object pixels are visible.
            wait_dots = oam_x == 0 ? 5 : std::max(0, 5 - (tile_position % 8));
            previous_tile = tile;
        }
        const auto stall = static_cast<std::uint8_t>(6 + wait_dots);
        if (model_ == Model::dmg) {
            // Sprite matching happens in the eight-pixel prelude to LCD
            // output. Fetching waits for the BG fetcher's drain phase.
            sprite.match_dot = kMode2Dots + 7 + oam_x + (scx & 7) + penalty;
            sprite.fetch_dot = sprite.match_dot - 1 + wait_dots;
            sprite.stall = stall;
        }
        penalty += stall;
        // OBJ matching uses the OAM X coordinate, eight columns ahead
        // of LCD output, while the next BG tile is being fetched.
        const auto fetch_column = (oam_x + bg_fetch_.fine_scroll) / 8U;
        if (fetch_column < bg_fetch_.obj_stall.size()) {
            bg_fetch_.obj_stall[fetch_column] += stall;
        }
        if (uses_dmg_palettes()) {
            // A fetch pauses the pixel clock at the object's left edge.
            // Offscreen-left objects delay the first visible column.
            if (sprite.x < 0) {
                dmg_output_dot_ += stall;
            } else {
                dmg_obj_stall_[sprite.x] += stall;
            }
        }
    }
    return penalty;
}

void Ppu::fetch_dmg_sprite() noexcept {
    for (; dmg_sprite_fetch_index_ < dmg_sprite_count_; ++dmg_sprite_fetch_index_) {
        auto& sprite = dmg_sprites_[dmg_sprite_fetch_index_];
        if (sprite.fetch_dot == 0) {
            return;
        }
        const auto trigger_dot = std::min(sprite.match_dot, sprite.fetch_dot);
        if (dot_ == trigger_dot && (registers_[0] & 2U) == 0) {
            release_dmg_obj_stall(sprite.stall, dot_);
            continue;
        }
        if (dot_ < sprite.fetch_dot) {
            return;
        }
        const auto phase = dot_ - sprite.fetch_dot;
        if (phase == 0) {
            const auto base = static_cast<std::size_t>(sprite.index) * 4U;
            sprite.tile = oam_[base + 2U];
            sprite.attributes = oam_[base + 3U];
            return;
        }
        // At the right edge, the rounded Mode 3 boundary can coincide
        // with the last OBJ read.
        const bool read_high = dot_ == std::min<int>(sprite.fetch_dot + 6, mode3_end_);
        if (phase != 3 && !read_high) {
            return;
        }
        // Mode 2 decided visibility. During each VRAM read, LCDC.2 selects
        // address bit 4 from either the OAM tile index or the flipped row.
        // https://ajoneil.github.io/dmg-timing-spec/sprite-pipeline/lcdc-paths.html
        auto row = static_cast<std::uint8_t>(ly_ - sprite.y);
        if ((sprite.attributes & 0x40U) != 0) {
            row ^= 15U;
        }
        const auto tile = (registers_[0] & 4U) != 0
            ? static_cast<std::uint8_t>((sprite.tile & 0xFEU) | (row >> 3U))
            : sprite.tile;
        const auto offset = tile_row_offset(tile, true, row & 7U);
        if (!read_high) {
            sprite.low_plane = vram_[0][offset];
            return;
        }
        sprite.high_plane = vram_[0][offset + 1U];
        // Stacked sprites can begin the next six-dot fetch on this dot.
    }
}

void Ppu::release_dmg_obj_stall(std::uint8_t dots, std::uint16_t next_dot) noexcept {
    if (dots == 0) {
        return;
    }
    auto& sprite = dmg_sprites_[dmg_sprite_fetch_index_];
    sprite.stall -= dots;
    mode3_end_ -= dots;
    const auto x = std::max(0, sprite.x);
    if (sprite.x >= 0) {
        dmg_obj_stall_[x] -= dots;
    }
    if (dmg_output_x_ == static_cast<std::size_t>(x)) {
        dmg_output_dot_ = std::max<int>(next_dot, dmg_output_dot_ - dots);
    }
    if (dmg_window_x_ == sprite.x + 8 || (sprite.x < 0 && dmg_window_x_ == 0)) {
        dmg_window_match_dot_ = std::max<int>(next_dot, dmg_window_match_dot_ - dots);
    }
    auto& bg = bg_fetch_;
    const auto column = (sprite.x + 8 + bg.fine_scroll) / 8U;
    if (column < bg.obj_stall.size()) {
        const auto bg_dots = std::min(bg.obj_stall[column], dots);
        bg.obj_stall[column] -= bg_dots;
        if (bg.stage == BgFetch::Stage::map && bg.next_dot > dot_ &&
            (bg.left + bg.fine_scroll) / 8 == static_cast<int>(column + 1)) {
            bg.next_dot = std::max<int>(next_dot, bg.next_dot - bg_dots);
        }
    }
    for (auto i = dmg_sprite_fetch_index_ + 1; i < dmg_sprite_count_; ++i) {
        auto& later = dmg_sprites_[i];
        if (later.fetch_dot != 0) {
            later.fetch_dot = std::max<int>(next_dot, later.fetch_dot - dots);
            later.match_dot = std::max<int>(next_dot, later.match_dot - dots);
        }
    }
}

void Ppu::fetch_bg() noexcept {
    // The map read and each bitplane have separate address stages. BG_MAP
    // and coarse SCX only affect the map read; SCY and LCDC.4 are live again
    // at each bitplane read. Fine SCX only controls the startup discard.
    // https://ajoneil.github.io/dmg-timing-spec/bg-pipeline/fetcher.html
    auto& fetch = bg_fetch_;
    const auto y = dmg_window_active_ ? window_line_
                                    : static_cast<std::uint8_t>(ly_ + registers_[2]);
    const auto bg_column = (fetch.left + fetch.fine_scroll) / 8;
    if (fetch.stage == BgFetch::Stage::map) {
        const auto map_bit = dmg_window_active_ ? 0x40U : 0x08U;
        const auto map = (registers_[0] & map_bit) != 0 ? 0x1C00U : 0x1800U;
        const auto column = dmg_window_active_ ? fetch.window_column
                                              : bg_column + (registers_[3] >> 3U);
        const auto address = map + (y / 8U) * 32U + (column & 31U);
        fetch.tile = vram_[0][address];
        fetch.tile_attributes = uses_dmg_palettes() ? 0 : vram_[1][address];
        fetch.stage = BgFetch::Stage::low;
        fetch.next_dot += 2;
        return;
    }

    const auto attrs = fetch.tile_attributes;
    const auto bank = (attrs >> 3U) & 1U;
    const auto tile_y = (y & 7U) ^ ((attrs & 0x40U) ? 7U : 0U);
    const auto row = tile_row_offset(fetch.tile, (registers_[0] & 0x10U) != 0, tile_y);
    if (fetch.stage == BgFetch::Stage::low) {
        fetch.low_plane = vram_[bank][row];
        fetch.stage = BgFetch::Stage::high;
        fetch.next_dot += 2;
        return;
    }

    const auto high_plane = vram_[bank][row + 1U];
    for (int pixel = 0; pixel < 8; ++pixel) {
        const int x = fetch.left + pixel;
        if (x >= 0 && x < static_cast<int>(kWidth)) {
            const auto bit = (attrs & 0x20U) ? pixel : 7 - pixel;
            fetch.colors[x] = static_cast<std::uint8_t>(
                ((fetch.low_plane >> bit) & 1U) | (((high_plane >> bit) & 1U) << 1U));
            fetch.attributes[x] = attrs;
        }
    }
    // Like the line's startup fetch, the window restart closes after six
    // dots. Subsequent tiles have a two-dot drain phase after the reads.
    // Apply the scheduled OBJ delay at that boundary.
    fetch.next_dot += (fetch.window_restart ? 2 : 4) + fetch.obj_stall[bg_column];
    fetch.window_restart = false;
    fetch.left += 8;
    if (dmg_window_active_) {
        ++fetch.window_column;
    }
    fetch.stage = BgFetch::Stage::map;
    if (fetch.left >= static_cast<int>(kWidth)) {
        fetch.next_dot = 0;
    }
}

void Ppu::start_dmg_window(std::uint8_t wx, std::uint16_t delay) noexcept {
    auto& fetch = bg_fetch_;
    dmg_window_active_ = true;
    dmg_window_pending_dot_ = 0;
    fetch.left = int(wx) + delay - 7;
    dmg_window_stall_ = kWindowStartupDots;
    if (wx == 0) {
        // The window reset precedes the fine-scroll match. A late SCX
        // write still feeds the startup discard and nonzero fine scroll
        // takes a further clock to release it after the restart.
        const auto fine_scroll = registers_[3] & 7U;
        const int delta = int(fine_scroll) - fetch.fine_scroll;
        dmg_output_dot_ += delta;
        mode3_end_ += delta;
        fetch.fine_scroll = fine_scroll;
        fetch.left -= fine_scroll;
        dmg_window_stall_ += fine_scroll != 0;
    }
    fetch.window_column = 0;
    fetch.stage = BgFetch::Stage::map;
    fetch.next_dot = dot_ + 2;
    fetch.window_restart = true;
    if (fetch.left <= 0) {
        // Offscreen-left OBJ fetches delayed the comparator itself and
        // have already completed before the window starts fetching.
        fetch.obj_stall[0] = 0;
    }
    dmg_window_stall_x_ = std::max(0, fetch.left);
    dmg_window_match_dot_ += dmg_window_stall_;
    mode3_end_ += dmg_window_stall_;
}

void Ppu::tick_dmg_window() noexcept {
    // The WY match arms the horizontal comparator for the frame. A WX
    // match restarts the shared tile fetcher and discards the prefetched BG
    // pixels at the handoff. Clearing LCDC.5 disarms the current activation
    // without restarting the fetcher, so another WX match can start again.
    // https://ajoneil.github.io/dmg-timing-spec/window.html
    const bool match = window_y_triggered_ && dmg_window_x_ == wx_;
    // Matches at the far right edge cannot refill the shifter before the
    // visible pixel stream ends.
    const bool can_start = match && !dmg_window_active_ && wx_ < 162;
    const bool start = can_start && (registers_[0] & 0x20U) != 0;
    auto& fetch = bg_fetch_;
    const int x = int(wx_) - 7;
    if (can_start && !start) {
        dmg_window_pending_x_ = wx_;
        dmg_window_pending_dot_ = dot_;
    }
    if (start) {
        start_dmg_window(wx_, 0);
    } else if (model_ == Model::dmg && match && x >= 0 && x < static_cast<int>(kWidth) &&
               ((x - fetch.left) % 8) == 0) {
        // A WX match during the fetcher's drain pulse slips the shifter load
        // by a dot, even if the active window cannot (re)start. The shifter
        // outputs a zero before the new tile reaches it.
        // https://ajoneil.github.io/dmg-timing-spec/window/edge-cases.html
        std::move_backward(fetch.colors.begin() + x, fetch.colors.end() - 1,
                           fetch.colors.end());
        fetch.colors[x] = 0;
        ++fetch.left;
        if (fetch.next_dot != 0) {
            ++fetch.next_dot;
        }
    }
    if (dmg_window_x_ == 0) {
        dmg_window_match_dot_ += bg_fetch_.fine_scroll;
    }
    ++dmg_window_x_;
    ++dmg_window_match_dot_;
    if (dmg_window_x_ > 7 && dmg_window_x_ - 7 < static_cast<int>(kWidth)) {
        dmg_window_match_dot_ += dmg_obj_stall_[dmg_window_x_ - 7];
    }
}

void Ppu::set_mode(std::uint8_t mode, std::uint8_t& requests) noexcept {
    mode_ = mode;
    if (uses_dmg_palettes() && mode == kStatMode2) {
        if (model_ == Model::dmg) {
            dmg_sprite_count_ = 0;
        } else {
            window_y_triggered_ = window_y_triggered_ || ly_ == wy_;
        }
        dmg_output_x_ = 0;
        bgp_write_x_ = kWidth;
    }
    requests |= update_stat_line();
}

void Ppu::sample_dmg_palettes() noexcept {
    if (dmg_output_x_ == dmg_window_stall_x_) {
        dmg_output_dot_ += dmg_window_stall_;
        dmg_window_stall_x_ = kWidth;
        return;
    }
    // The CPU delivers its palette writes between dot advances, after the
    // preceding LCD clock. Only visible clocks consume an output column.
    dmg_pixel_palettes_[dmg_output_x_] = {bgp_output_, obp0_, obp1_};
    dmg_pixel_bg_enabled_[dmg_output_x_] = dmg_bg_output_enabled_;
    dmg_bg_output_enabled_ = (registers_[0] & 1U) != 0;
    // OBJ enable gates the pixel mux independently of the sprite fetch.
    // A falling DMG enable can overlap an already scheduled output clock.
    dmg_pixel_obj_enabled_[dmg_output_x_] = (registers_[0] & 2U) != 0 || dmg_obj_off_overlap_;
    dmg_obj_off_overlap_ = false;
    bgp_output_ = bgp_;
    if (mode_ == kStatMode0) {
        // Keep the existing STAT/access timing. The last LCD clocks can trail
        // that boundary; their color indices were composed at mode 3 exit.
        shade_dmg_pixel(dmg_output_x_);
    }
    ++dmg_output_x_;
    if (dmg_output_x_ < kWidth) {
        dmg_output_dot_ += 1 + dmg_obj_stall_[dmg_output_x_];
    }
}

void Ppu::set_dmg_pixel(
    std::size_t x, std::uint8_t color, DmgPalette palette
) noexcept {
    dmg_pixels_[x] = {color, palette};
    if (x < dmg_output_x_) {
        shade_dmg_pixel(x);
    }
}

void Ppu::shade_dmg_pixel(std::size_t x) noexcept {
    const auto [color, palette] = dmg_pixels_[x];
    const auto index = static_cast<std::size_t>(palette);
    const auto gated_color =
        palette == DmgPalette::bg && !dmg_pixel_bg_enabled_[x] ? std::uint8_t{0} : color;
    const auto shade = palette_shade(dmg_pixel_palettes_[x][index], gated_color);
    if (!cgb_compatibility_mode_) {
        write_pixel(working_frame_, x, ly_, shade);
    } else if (palette == DmgPalette::bg) {
        write_color_pixel(working_frame_, x, ly_, cgb_color(bg_palette_data_, 0, shade));
    } else {
        const std::uint8_t obj_palette = palette == DmgPalette::obj1 ? 1 : 0;
        write_color_pixel(working_frame_, x, ly_,
                          cgb_color(obj_palette_data_, obj_palette, shade));
    }
}

void Ppu::render_scanline() noexcept {
    if (ly_ >= kHeight) {
        return;
    }

    const bool native_color = model_ == Model::cgb && !cgb_compatibility_mode_;
    const bool window_enabled = native_color &&
                                 (registers_[0] & 0x20U) != 0 && ly_ >= wy_ &&
                                wx_ <= 166;
    const int window_left = int(wx_) - 7;
    const bool unsigned_tiles = (registers_[0] & 0x10U) != 0;
    const bool window_map_high = (registers_[0] & 0x40U) != 0;
    bool window_used = false;
    std::array<std::uint8_t, kWidth> bg_colors{};
    std::array<std::uint8_t, kWidth> bg_attributes{};

    for (std::size_t x = 0; x < kWidth; ++x) {
        std::uint8_t color = 0;
        std::uint8_t attributes = 0;
        bool use_window = false;
        if (window_enabled && static_cast<int>(x) >= window_left) {
            use_window = true;
            window_used = true;
        }
        if (uses_dmg_palettes()) {
            bg_colors[x] = bg_fetch_.colors[x];
            set_dmg_pixel(x, bg_colors[x], DmgPalette::bg);
            continue;
        }
        if (use_window) {
            const auto pixel_x = static_cast<std::uint8_t>(static_cast<int>(x) - window_left);
            const auto pixel_y = window_line_;
            const auto map_base = window_map_high ? 0x1C00U : 0x1800U;
            const auto map_offset = static_cast<std::uint16_t>(
                map_base + (pixel_y / 8U) * 32U + pixel_x / 8U
            );
            const auto tile = vram_[0][map_offset];
            attributes = vram_[1][map_offset];
            const auto tile_x = (pixel_x & 7U) ^ ((attributes & 0x20U) ? 7U : 0U);
            const auto tile_y = (pixel_y & 7U) ^ ((attributes & 0x40U) ? 7U : 0U);
            color = tile_pixel(tile, unsigned_tiles, tile_x, tile_y,
                               static_cast<std::uint8_t>((attributes >> 3U) & 1U));
        } else {
            color = bg_fetch_.colors[x];
            attributes = bg_fetch_.attributes[x];
        }
        bg_colors[x] = color;
        bg_attributes[x] = attributes;
        if (native_color) {
            write_color_pixel(
                working_frame_, x, ly_,
                cgb_color(bg_palette_data_, attributes & 0x07U, color)
            );
        } else {
            set_dmg_pixel(x, color, DmgPalette::bg);
        }
    }
    if (window_used) {
        ++window_line_;
    }

    if (native_color && (registers_[0] & 0x02U) == 0) {
        return;
    }

    const int height = (registers_[0] & 0x04U) != 0 ? 16 : 8;
    ScanlineSprites cgb_sprites{};
    std::size_t cgb_count = 0;
    if (model_ == Model::cgb) {
        for (std::uint8_t index = 0; index < 40 && cgb_count < cgb_sprites.size(); ++index) {
            select_sprite(cgb_sprites, cgb_count, index);
        }
    }
    const auto& selected = model_ == Model::dmg ? dmg_sprites_ : cgb_sprites;
    const auto selected_count = model_ == Model::dmg ? dmg_sprite_fetch_index_ : cgb_count;

    for (std::size_t x = 0; x < kWidth; ++x) {
        if (!native_color && !(x < dmg_output_x_
                ? dmg_pixel_obj_enabled_[x] : (registers_[0] & 2U) != 0)) {
            continue;
        }
        const Sprite* winner = nullptr;
        std::uint8_t winner_color = 0;
        for (std::size_t i = 0; i < selected_count; ++i) {
            const auto& sprite = selected[i];
            if (static_cast<int>(x) < sprite.x || static_cast<int>(x) >= sprite.x + 8) {
                continue;
            }
            int row = static_cast<int>(ly_) - sprite.y;
            int column = static_cast<int>(x) - sprite.x;
            if ((sprite.attributes & 0x40U) != 0) row = height - 1 - row;
            if ((sprite.attributes & 0x20U) != 0) column = 7 - column;
            std::uint8_t tile = sprite.tile;
            if (height == 16) {
                tile &= 0xFEU;
                tile = static_cast<std::uint8_t>(tile + row / 8);
                row %= 8;
            }
            const auto color = model_ == Model::dmg
                ? static_cast<std::uint8_t>(((sprite.low_plane >> (7 - column)) & 1U) |
                                            (((sprite.high_plane >> (7 - column)) & 1U) << 1U))
                : tile_pixel(tile, true, static_cast<std::uint8_t>(column),
                                          static_cast<std::uint8_t>(row),
                                          native_color
                                              ? static_cast<std::uint8_t>(
                                                    (sprite.attributes >> 3U) & 1U
                                                )
                                              : 0);
            if (color == 0) {
                continue;
            }
            const bool cgb_oam_order = native_color && obj_priority_mode_ == 0;
            if (winner == nullptr ||
                (cgb_oam_order && sprite.index < winner->index) ||
                (!cgb_oam_order &&
                 (sprite.x < winner->x ||
                  (sprite.x == winner->x && sprite.index < winner->index)))) {
                winner = &sprite;
                winner_color = color;
            }
        }
        if (winner == nullptr) {
            continue;
        }
        if (native_color) {
            if ((registers_[0] & 0x01U) != 0 && bg_colors[x] != 0 &&
                ((bg_attributes[x] & 0x80U) != 0 ||
                 (winner->attributes & 0x80U) != 0)) {
                continue;
            }
            write_color_pixel(
                working_frame_, x, ly_,
                cgb_color(
                    obj_palette_data_,
                    winner->attributes & 0x07U,
                    winner_color
                )
            );
        } else {
            const bool bg_at_pixel = x < dmg_output_x_
                ? dmg_pixel_bg_enabled_[x] : (registers_[0] & 1U) != 0;
            if ((winner->attributes & 0x80U) != 0 && bg_colors[x] != 0 && bg_at_pixel) {
                continue;
            }
            const bool second_palette = (winner->attributes & 0x10U) != 0;
            set_dmg_pixel(x, winner_color,
                          second_palette ? DmgPalette::obj1 : DmgPalette::obj0);
        }
    }
}

void Ppu::clear_frame(Frame& frame) noexcept {
    for (std::size_t i = 0; i < frame.size(); i += 4) {
        frame[i] = 255;
        frame[i + 1] = 255;
        frame[i + 2] = 255;
        frame[i + 3] = 255;
    }
}

void Ppu::write_pixel(
    Frame& frame,
    std::size_t x,
    std::size_t y,
    std::uint8_t shade
) const noexcept {
    const auto offset = (y * kWidth + x) * 4U;
    const auto value = kShadeValues[shade & 0x03U];
    frame[offset] = value;
    frame[offset + 1U] = value;
    frame[offset + 2U] = value;
    frame[offset + 3U] = 255;
}

std::uint8_t Ppu::tile_pixel(
    std::uint8_t tile,
    bool unsigned_tiles,
    std::uint8_t x,
    std::uint8_t y,
    std::uint8_t bank
) const noexcept {
    const auto row = tile_row_offset(tile, unsigned_tiles, y);
    const auto bit = static_cast<std::uint8_t>(7U - x);
    return static_cast<std::uint8_t>(
        ((vram_[bank & 1U][row] >> bit) & 1U) |
        (((vram_[bank & 1U][row + 1U] >> bit) & 1U) << 1U)
    );
}

std::uint8_t Ppu::palette_shade(std::uint8_t palette, std::uint8_t color) noexcept {
    return static_cast<std::uint8_t>((palette >> (color * 2U)) & 0x03U);
}

std::uint32_t Ppu::cgb_color(
    const std::array<std::uint8_t, 0x40>& palette,
    std::uint8_t palette_number,
    std::uint8_t color
) const noexcept {
    const auto offset = static_cast<std::size_t>(palette_number & 7U) * 8U +
                       static_cast<std::size_t>(color & 3U) * 2U;
    const auto packed = static_cast<std::uint16_t>(
        palette[offset] | (static_cast<std::uint16_t>(palette[offset + 1U]) << 8U)
    );
    const auto expand = [](std::uint16_t component) {
        const auto value = static_cast<std::uint8_t>(component & 0x1FU);
        return static_cast<std::uint8_t>((value << 3U) | (value >> 2U));
    };
    const auto red = expand(packed);
    const auto green = expand(packed >> 5U);
    const auto blue = expand(packed >> 10U);
    return (static_cast<std::uint32_t>(red) << 16U) |
           (static_cast<std::uint32_t>(green) << 8U) | blue;
}

void Ppu::write_color_pixel(
    Frame& frame,
    std::size_t x,
    std::size_t y,
    std::uint32_t color
) const noexcept {
    const auto offset = (y * kWidth + x) * 4U;
    frame[offset] = static_cast<std::uint8_t>(color >> 16U);
    frame[offset + 1U] = static_cast<std::uint8_t>(color >> 8U);
    frame[offset + 2U] = static_cast<std::uint8_t>(color);
    frame[offset + 3U] = 255;
}

} // namespace steamgb
