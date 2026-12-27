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

struct Sprite {
    int x{};
    int y{};
    std::uint8_t tile{};
    std::uint8_t attributes{};
    std::uint8_t index{};
};

} // namespace

Ppu::Ppu(bool dmg_hardware) noexcept : dmg_hardware_(dmg_hardware) {
    // Pan Docs docs/reference/pandocs/Power_Up_Sequence.md, lines 302-313:
    // LCDC=91, STAT=85, LY/LYC/SCY/SCX/WY/WX=00, BGP=FC. OBP0/OBP1
    // are not initialized by the DMG boot ROM; use FF deterministically.
    // STAT=85 with LY=0 represents the short line-153 hand-off interval after
    // LY's early reset. The exact boot-ROM hand-off dot varies; four remaining
    // dots is a deterministic approximation before ordinary line-0 mode 2.
    dot_ = 452;
    clear_frame(frame_);
    clear_frame(working_frame_);
}

void Ppu::cpu_oam_bus_access(OamAccess access) noexcept {
    if (!dmg_hardware_ || !lcd_enabled() || mode_ != kStatMode2 ||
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
    case 0xFF44: return ly_;
    case 0xFF45: return registers_[4];
    case 0xFF47: return bgp_;
    case 0xFF48: return obp0_;
    case 0xFF49: return obp1_;
    case 0xFF4A: return wy_;
    case 0xFF4B: return wx_;
    default: return 0xFF;
    }
}

std::uint8_t Ppu::write_register(
    std::uint16_t address,
    std::uint8_t value
) noexcept {
    std::uint8_t requests = 0;
    switch (address) {
    case 0xFF40: {
        const bool was_enabled = lcd_enabled();
        registers_[0] = value;
        const bool now_enabled = lcd_enabled();
        if (was_enabled && !now_enabled) {
            ly_ = 0;
            dot_ = 0;
            mode_ = kStatMode0;
            boot_handoff_vblank_ = false;
            window_line_ = 0;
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
            coincidence_ = ly_ == registers_[4];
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
            coincidence_ = ly_ == registers_[4];
            requests |= update_stat_line();
        }
        break;
    case 0xFF47: bgp_ = value; break;
    case 0xFF48: obp0_ = value; break;
    case 0xFF49: obp1_ = value; break;
    case 0xFF4A: wy_ = value; break;
    case 0xFF4B: wx_ = value; break;
    default: break;
    }
    return requests;
}

std::uint8_t Ppu::tick(std::uint32_t t_cycles) noexcept {
    std::uint8_t requests = 0;
    for (std::uint32_t cycle = 0; cycle < t_cycles; ++cycle) {
        if (!lcd_enabled()) {
            continue;
        }
        ++dot_;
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
        if (ly_ < kHeight && dot_ == kMode2Dots) {
            // Fine SCX scrolling discards up to seven pixels at the start of
            // the line, extending mode 3 by the same number of dots. Each
            // selected OBJ can also stall the fetcher (Pan Docs, Rendering).
            mode3_end_ = static_cast<std::uint16_t>(
                kMode3End + (registers_[3] & 0x07U) + mode3_penalty()
            );
            set_mode(kStatMode3, requests);
        } else if (ly_ < kHeight && dot_ == mode3_end_) {
            render_scanline();
            set_mode(kStatMode0, requests);
        }

        if (dot_ >= kDotsPerLine) {
            dot_ = 0;
            ++ly_;
            coincidence_ = ly_ == registers_[4];
            if (ly_ == kHeight) {
                // DMG also requests STAT when the mode-2 interrupt source is
                // enabled as VBlank begins, even though STAT reports mode 1.
                // This edge is verified by the Mooneye vblank_stat_intr test.
                if ((registers_[1] & 0x20U) != 0) {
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
        (lcd_enabled() && mode_ == kStatMode3)) {
        return 0xFF;
    }
    return vram_[address - 0x8000U];
}

void Ppu::cpu_write_vram(std::uint16_t address, std::uint8_t value) noexcept {
    if (address >= 0x8000U && address <= 0x9FFFU &&
        (!lcd_enabled() || mode_ != kStatMode3)) {
        vram_[address - 0x8000U] = value;
    }
}

std::uint8_t Ppu::cpu_read_oam(std::uint16_t address) const noexcept {
    if (address < 0xFE00U || address > 0xFE9FU ||
        (lcd_enabled() && (mode_ == kStatMode2 || mode_ == kStatMode3))) {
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

std::uint8_t Ppu::dma_read_vram(std::uint16_t address) const noexcept {
    if (address < 0x8000U || address > 0x9FFFU) {
        return 0xFF;
    }
    return vram_[address - 0x8000U];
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
    return ly_;
}

std::uint8_t Ppu::stat_value() const noexcept {
    return static_cast<std::uint8_t>(
        0x80U | registers_[1] |
        (coincidence_ ? 0x04U : 0U) |
        mode()
    );
}

std::uint8_t Ppu::update_stat_line() noexcept {
    const auto stat = stat_value();
    // All enabled STAT sources share one wired-OR line. Keep the previous
    // level across mode/source changes so overlapping sources block a new
    // interrupt until every enabled condition has gone inactive.
    const bool line = (((stat & 0x08U) != 0) && mode() == kStatMode0) ||
                      (((stat & 0x10U) != 0) && mode() == kStatMode1) ||
                      (((stat & 0x20U) != 0) && mode() == kStatMode2) ||
                      (((stat & 0x40U) != 0) && (stat & 0x04U) != 0);
    const bool rising = line && !stat_line_;
    stat_line_ = line;
    return rising ? kStatRequest : 0;
}

std::uint16_t Ppu::mode3_penalty() const noexcept {
    if ((registers_[0] & 0x02U) == 0) {
        return 0;
    }

    const int height = (registers_[0] & 0x04U) != 0 ? 16 : 8;
    std::array<Sprite, 10> selected{};
    std::size_t selected_count = 0;
    for (std::uint8_t index = 0;
         index < 40 && selected_count < selected.size(); ++index) {
        const auto base = static_cast<std::size_t>(index) * 4U;
        const int top = static_cast<int>(oam_[base]) - 16;
        if (static_cast<int>(ly_) >= top &&
            static_cast<int>(ly_) < top + height) {
            selected[selected_count++] = Sprite{
                static_cast<int>(oam_[base + 1U]) - 8,
                top,
                oam_[base + 2U],
                oam_[base + 3U],
                index
            };
        }
    }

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
        const auto& sprite = selected[index];
        const int oam_x = sprite.x + 8;
        if (oam_x >= 168) {
            continue;
        }
        if (oam_x == 0) {
            // An OBJ at X=0 is wholly off-screen but always incurs the
            // documented 11-dot fetch penalty.
            penalty += 11;
            continue;
        }

        const int tile_position = oam_x + scx;
        const int tile = tile_position / 8;
        int wait_dots = 0;
        if (tile != previous_tile) {
            wait_dots = std::max(0, 5 - (tile_position % 8));
            previous_tile = tile;
        }
        penalty = static_cast<std::uint16_t>(penalty + 6 + wait_dots);
    }
    return penalty;
}

void Ppu::set_mode(std::uint8_t mode, std::uint8_t& requests) noexcept {
    mode_ = mode;
    requests |= update_stat_line();
}

void Ppu::render_scanline() noexcept {
    if (ly_ >= kHeight) {
        return;
    }

    const bool bg_enabled = (registers_[0] & 0x01U) != 0;
    const bool window_enabled = bg_enabled && (registers_[0] & 0x20U) != 0 &&
                                ly_ >= wy_ && wx_ <= 166;
    const bool unsigned_tiles = (registers_[0] & 0x10U) != 0;
    const bool window_map_high = (registers_[0] & 0x40U) != 0;
    const bool bg_map_high = (registers_[0] & 0x08U) != 0;
    bool window_used = false;
    std::array<std::uint8_t, kWidth> bg_colors{};

    for (std::size_t x = 0; x < kWidth; ++x) {
        std::uint8_t color = 0;
        bool use_window = false;
        const int window_left = static_cast<int>(wx_) - 7;
        if (window_enabled && static_cast<int>(x) >= window_left) {
            use_window = true;
            window_used = true;
        }
        if (bg_enabled) {
            std::uint8_t pixel_x;
            std::uint8_t pixel_y;
            std::uint16_t map_base;
            if (use_window) {
                pixel_x = static_cast<std::uint8_t>(
                    static_cast<int>(x) - window_left
                );
                pixel_y = window_line_;
                map_base = window_map_high ? 0x1C00U : 0x1800U;
            } else {
                pixel_x = static_cast<std::uint8_t>(registers_[3] + x);
                pixel_y = static_cast<std::uint8_t>(registers_[2] + ly_);
                map_base = bg_map_high ? 0x1C00U : 0x1800U;
            }
            const auto map_offset = static_cast<std::uint16_t>(
                map_base + (pixel_y / 8U) * 32U + pixel_x / 8U
            );
            const auto tile = vram_[map_offset];
            color = tile_pixel(tile, unsigned_tiles, pixel_x & 7U, pixel_y & 7U);
        }
        bg_colors[x] = color;
        write_pixel(working_frame_, x, ly_, palette_shade(bgp_, color));
    }
    if (window_used) {
        ++window_line_;
    }

    if ((registers_[0] & 0x02U) == 0) {
        return;
    }

    const int height = (registers_[0] & 0x04U) != 0 ? 16 : 8;
    std::array<Sprite, 10> selected{};
    std::size_t selected_count = 0;
    for (std::uint8_t index = 0; index < 40 && selected_count < selected.size(); ++index) {
        const auto base = static_cast<std::size_t>(index) * 4U;
        const int top = static_cast<int>(oam_[base]) - 16;
        if (static_cast<int>(ly_) >= top && static_cast<int>(ly_) < top + height) {
            selected[selected_count++] = Sprite{
                static_cast<int>(oam_[base + 1U]) - 8,
                top,
                oam_[base + 2U],
                oam_[base + 3U],
                index
            };
        }
    }

    for (std::size_t x = 0; x < kWidth; ++x) {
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
            const auto color = tile_pixel(tile, true, static_cast<std::uint8_t>(column),
                                          static_cast<std::uint8_t>(row));
            if (color == 0) {
                continue;
            }
            if (winner == nullptr || sprite.x < winner->x ||
                (sprite.x == winner->x && sprite.index < winner->index)) {
                winner = &sprite;
                winner_color = color;
            }
        }
        if (winner == nullptr) {
            continue;
        }
        if ((winner->attributes & 0x80U) != 0 && bg_colors[x] != 0) {
            continue;
        }
        const auto palette = (winner->attributes & 0x10U) != 0 ? obp1_ : obp0_;
        write_pixel(working_frame_, x, ly_, palette_shade(palette, winner_color));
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
    std::uint8_t y
) const noexcept {
    std::size_t tile_offset;
    if (unsigned_tiles) {
        tile_offset = static_cast<std::size_t>(tile) * 16U;
    } else {
        const auto signed_tile = static_cast<std::int8_t>(tile);
        tile_offset = static_cast<std::size_t>(0x1000 + signed_tile * 16);
    }
    const auto row = tile_offset + static_cast<std::size_t>(y) * 2U;
    const auto bit = static_cast<std::uint8_t>(7U - x);
    return static_cast<std::uint8_t>(
        ((vram_[row] >> bit) & 1U) | (((vram_[row + 1U] >> bit) & 1U) << 1U)
    );
}

std::uint8_t Ppu::palette_shade(std::uint8_t palette, std::uint8_t color) noexcept {
    return static_cast<std::uint8_t>((palette >> (color * 2U)) & 0x03U);
}

} // namespace steamgb
