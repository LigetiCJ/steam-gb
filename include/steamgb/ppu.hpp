#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace steamgb {

enum class Model : std::uint8_t {
    dmg,
    cgb,
};

/// First-pass PPU. Models the LCD-enable startup phase, fine-SCX scrolling,
/// and OBJ fetch penalties, but uses scanline rendering rather than a pixel
/// FIFO; mid-line register effects and window timing penalties are not modeled.
/// CGB mode adds banked VRAM, map attributes, color palettes, and layer/object
/// priority. Both modes omit STAT-write/OAM-corruption quirks and line-153's
/// LY reset. Starts at a deterministic post-boot handoff state. The CPU bus
/// advances this unit in four-T-cycle chunks, so CPU accesses on a PPU
/// transition cannot be resolved at their exact sub-cycle sampling point.
class Ppu final {
public:
    static constexpr std::size_t kWidth = 160;
    static constexpr std::size_t kHeight = 144;
    static constexpr std::size_t kFrameBytes = kWidth * kHeight * 4;
    using Frame = std::array<std::uint8_t, kFrameBytes>;

    explicit Ppu(Model model = Model::dmg) noexcept;

    [[nodiscard]] std::uint8_t read_register(std::uint16_t address) const noexcept;
    /// Returns IF bits requested by a STAT edge, if any.
    [[nodiscard]] std::uint8_t write_register(
        std::uint16_t address,
        std::uint8_t value
    ) noexcept;
    [[nodiscard]] std::uint8_t read_cgb_register(std::uint16_t address) const noexcept;
    void write_cgb_register(std::uint16_t address, std::uint8_t value) noexcept;
    /// Advance one normal-speed DMG T-cycle (one PPU dot).
    [[nodiscard]] std::uint8_t tick(std::uint32_t t_cycles) noexcept;

    [[nodiscard]] std::uint8_t cpu_read_vram(std::uint16_t address) const noexcept;
    void cpu_write_vram(std::uint16_t address, std::uint8_t value) noexcept;
    [[nodiscard]] std::uint8_t cpu_read_oam(std::uint16_t address) const noexcept;
    void cpu_write_oam(std::uint16_t address, std::uint8_t value) noexcept;

    [[nodiscard]] std::uint8_t dma_read_vram(std::uint16_t address) const noexcept;
    void dma_write_vram(std::uint8_t bank, std::uint16_t address,
                        std::uint8_t value) noexcept;
    void dma_write_oam(std::uint8_t offset, std::uint8_t value) noexcept;

    [[nodiscard]] std::span<const std::uint8_t> frame_rgba() const noexcept;
    [[nodiscard]] bool consume_frame_ready() noexcept;
    [[nodiscard]] bool lcd_enabled() const noexcept;
    [[nodiscard]] std::uint8_t mode() const noexcept;
    [[nodiscard]] std::uint8_t ly() const noexcept;
    [[nodiscard]] bool in_hblank() const noexcept;

private:
    Model model_{Model::dmg};
    static constexpr std::uint8_t kStatMode0 = 0;
    static constexpr std::uint8_t kStatMode1 = 1;
    static constexpr std::uint8_t kStatMode2 = 2;
    static constexpr std::uint8_t kStatMode3 = 3;
    static constexpr std::uint16_t kDotsPerLine = 456;
    static constexpr std::uint8_t kMode2Dots = 80;
    static constexpr std::uint16_t kMode3End = 252;

    std::array<std::array<std::uint8_t, 0x2000>, 2> vram_{};
    std::array<std::uint8_t, 0x40> bg_palette_data_{};
    std::array<std::uint8_t, 0x40> obj_palette_data_{};
    std::uint8_t vram_bank_{};
    std::uint8_t bg_palette_index_{};
    std::uint8_t obj_palette_index_{};
    std::uint8_t obj_priority_mode_{};
    std::array<std::uint8_t, 0xA0> oam_{};
    std::array<std::uint8_t, 5> registers_{
        0x91, 0x00, 0x00, 0x00, 0x00
    }; // LCDC, STAT enables, SCY, SCX, LYC
    std::uint8_t bgp_{0xFC};
    std::uint8_t obp0_{0xFF};
    std::uint8_t obp1_{0xFF};
    std::uint8_t wy_{};
    std::uint8_t wx_{};
    std::uint8_t ly_{};
    std::uint16_t dot_{};
    std::uint16_t mode3_end_{kMode3End};
    std::uint8_t mode_{kStatMode1};
    bool coincidence_{true};
    bool boot_handoff_vblank_{true};
    bool stat_line_{};
    std::uint8_t window_line_{};
    Frame frame_{};
    Frame working_frame_{};
    bool frame_ready_{};

    [[nodiscard]] std::uint8_t stat_value() const noexcept;
    [[nodiscard]] std::uint8_t update_stat_line() noexcept;
    [[nodiscard]] std::uint16_t mode3_penalty() const noexcept;
    void set_mode(std::uint8_t mode, std::uint8_t& requests) noexcept;
    void render_scanline() noexcept;
    void clear_frame(Frame& frame) noexcept;
    void write_pixel(Frame& frame, std::size_t x, std::size_t y,
                     std::uint8_t shade) const noexcept;
    [[nodiscard]] std::uint8_t tile_pixel(std::uint8_t tile, bool unsigned_tiles,
                                          std::uint8_t x, std::uint8_t y,
                                          std::uint8_t bank = 0) const noexcept;
    [[nodiscard]] static std::uint8_t palette_shade(
        std::uint8_t palette, std::uint8_t color) noexcept;
    [[nodiscard]] std::uint32_t cgb_color(
        const std::array<std::uint8_t, 0x40>& palette,
        std::uint8_t palette_number,
        std::uint8_t color
    ) const noexcept;
    void write_color_pixel(Frame& frame, std::size_t x, std::size_t y,
                           std::uint32_t color) const noexcept;
};

} // namespace steamgb
