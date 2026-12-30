// SPDX-License-Identifier: Apache-2.0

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

enum class CgbRevision : std::uint8_t {
    cgb0,
    cgb_abcde, // Shared DIV handoff; uses the CPU CGB-C raster profile.
    cgb_d,     // CGB-D/E share the BG row latch.
};

/// Models the LCD-enable startup phase, fine-SCX scrolling, OBJ fetch
/// penalties, live background/window and OBJ fetches, and palette sampling.
/// Fetched pixels are composed at the end of mode 3.
/// STAT reads carry a four-dot cycle context and CPU writes can carry their T4F
/// phase for edge-sensitive bus behavior.
class Ppu final {
public:
    static constexpr std::size_t kWidth = 160;
    static constexpr std::size_t kHeight = 144;
    static constexpr std::size_t kFrameBytes = kWidth * kHeight * 4;
    using Frame = std::array<std::uint8_t, kFrameBytes>;

    /// Captures the PPU-side state at the beginning of one STAT read M-cycle.
    /// Obtain with begin_status_read(), then pass to read_status() after the
    /// CPU/bus has advanced exactly four T-cycles to its data sampling point.
    class StatusReadContext final {
    private:
        friend class Ppu;
        std::uint16_t dot_{};
        std::uint16_t mode3_end_{};
        std::uint8_t mode_{};
        std::uint8_t ly_{};
        bool coincidence_{};
        bool lcd_enabled_{};
    };

    /// Captures the PPU phase at the beginning of a CPU OAM-write M-cycle.
    /// Pass it with the write at the bus's CUPA/strobe event, not at cycle
    /// start or after the cycle has been fully advanced.
    class OamWriteContext final {
    private:
        friend class Ppu;
        std::uint16_t dot_{};
        std::uint8_t ly_{};
        std::uint8_t mode_{};
        bool lcd_enabled_{};
    };

    explicit Ppu(Model model = Model::dmg,
                 bool cgb_compatibility_mode = false,
                 CgbRevision revision = CgbRevision::cgb_abcde) noexcept;
    enum class OamAccess : std::uint8_t { none, read, write, read_write };
    void cpu_oam_bus_access(OamAccess access) noexcept;

    [[nodiscard]] std::uint8_t read_register(std::uint16_t address) const noexcept;
    [[nodiscard]] StatusReadContext begin_status_read() const noexcept;
    [[nodiscard]] std::uint8_t read_status(
        const StatusReadContext& context
    ) const noexcept;
    /// Use for CPU register writes delivered at the bus's T4F callback;
    /// direct PPU tests/tools should use write_register().
    [[nodiscard]] std::uint8_t cpu_write_register(
        std::uint16_t address,
        std::uint8_t value
    ) noexcept;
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
    /// Begin before advancing a CPU OAM-write M-cycle. The bus must perform
    /// DMA arbitration and pass this token once at the write-strobe event.
    [[nodiscard]] OamWriteContext begin_cpu_oam_write() const noexcept;
    /// The contextual overload admits only a mode-2-to-3 CUPA/permit overlap;
    /// all other mode locks match the ordinary overload above.
    void cpu_write_oam(
        std::uint16_t address,
        std::uint8_t value,
        const OamWriteContext& context
    ) noexcept;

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
    bool cgb_compatibility_mode_{};
    bool cgb_latched_bg_y_{};
    bool cgb_c_timing_{};
    [[nodiscard]] bool uses_dmg_palettes() const noexcept {
        return model_ == Model::dmg || cgb_compatibility_mode_;
    }
    bool window_y_triggered_{};
    void corrupt_oam_write(std::uint8_t row) noexcept;
    void corrupt_oam_read(std::uint8_t row) noexcept;
    void corrupt_oam_read_write(std::uint8_t row) noexcept;
    static constexpr std::uint8_t kStatMode0 = 0;
    static constexpr std::uint8_t kStatMode1 = 1;
    static constexpr std::uint8_t kStatMode2 = 2;
    static constexpr std::uint8_t kStatMode3 = 3;
    static constexpr std::uint16_t kDotsPerLine = 456;
    static constexpr std::uint8_t kMode2Dots = 80;
    static constexpr std::uint16_t kMode3End = 252;

    enum class DmgPalette : std::uint8_t { bg, obj0, obj1 };
    struct DmgPixel {
        std::uint8_t color;
        DmgPalette palette;
    };

    struct Sprite {
        int x{};
        int y{};
        std::uint8_t tile{};
        std::uint8_t attributes{};
        std::uint8_t index{};
        std::uint8_t stall{};
        std::uint16_t match_dot{};
        std::uint16_t fetch_dot{};
        std::uint8_t low_plane{};
        std::uint8_t high_plane{};
    };
    using ScanlineSprites = std::array<Sprite, 10>;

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
    std::array<std::array<std::uint8_t, 3>, kWidth> dmg_pixel_palettes_{};
    std::array<bool, kWidth> dmg_pixel_bg_enabled_{};
    std::array<bool, kWidth> dmg_pixel_obj_enabled_{};
    std::array<DmgPixel, kWidth> dmg_pixels_{};
    std::array<std::uint8_t, kWidth> dmg_obj_stall_{};
    ScanlineSprites dmg_sprites_{};
    std::size_t dmg_sprite_count_{};
    std::size_t dmg_sprite_fetch_index_{};
    struct BgFetch {
        enum class Stage : std::uint8_t { map, low, high };

        std::array<std::uint8_t, kWidth> colors{};
        std::array<std::uint8_t, kWidth> attributes{};
        std::array<std::uint8_t, kWidth / 8 + 1> obj_stall{};
        Stage stage{Stage::map};
        std::uint16_t next_dot{};
        int left{};
        std::uint8_t fine_scroll{};
        std::uint8_t window_column{};
        std::uint8_t tile{};
        std::uint8_t low_plane{};
        std::uint8_t tile_attributes{};
        std::uint8_t tile_y{};
        bool window_restart{};
    } bg_fetch_;
    bool dmg_window_active_{};
    std::uint8_t dmg_window_x_{};
    std::uint8_t dmg_window_pending_x_{};
    std::uint16_t dmg_window_pending_dot_{};
    std::uint16_t dmg_window_match_dot_{};
    std::size_t dmg_window_stall_x_{kWidth};
    std::uint16_t dmg_window_stall_{};
    std::size_t dmg_output_x_{};
    std::uint16_t dmg_output_dot_{};
    std::size_t bgp_write_x_{kWidth};
    std::uint8_t bgp_output_{0xFC};
    bool dmg_bg_output_enabled_{true};
    bool dmg_obj_off_overlap_{};
    std::uint8_t cgb_layer_gate_{1};
    std::uint8_t cgb_layer_gate_delay_{};
    std::uint8_t cgb_last_tile_data_{};
    bool cgb_tileset_bus_held_{};
    std::uint16_t cgb_tileset_edge_dot_{};
    std::uint8_t cgb_obj_bus_value_{};
    std::uint16_t cgb_obj_bus_dot_{};
    Frame frame_{};
    Frame working_frame_{};
    bool frame_ready_{};

    [[nodiscard]] std::uint8_t stat_value() const noexcept;
    [[nodiscard]] std::uint8_t update_stat_line() noexcept;
    [[nodiscard]] bool cpu_oam_read_locked() const noexcept;
    [[nodiscard]] std::uint16_t mode3_penalty() noexcept;
    void select_sprite(ScanlineSprites& sprites, std::size_t& count,
                       std::uint8_t index) const noexcept;
    void fetch_dmg_sprite() noexcept;
    void release_dmg_obj_stall(std::uint8_t dots, std::uint16_t next_dot) noexcept;
    void fetch_bg() noexcept;
    void tick_dmg_window() noexcept;
    void start_dmg_window(std::uint8_t wx, std::uint16_t delay) noexcept;
    void sample_dmg_palettes() noexcept;
    void set_dmg_pixel(std::size_t x, std::uint8_t color, DmgPalette palette) noexcept;
    void shade_dmg_pixel(std::size_t x) noexcept;
    void set_mode(std::uint8_t mode, std::uint8_t& requests) noexcept;
    void render_scanline() noexcept;
    void clear_frame(Frame& frame) noexcept;
    void write_pixel(Frame& frame, std::size_t x, std::size_t y,
                     std::uint8_t shade) const noexcept;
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
