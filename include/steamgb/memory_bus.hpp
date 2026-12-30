// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/apu.hpp"
#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/ppu.hpp"
#include "steamgb/serial.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace steamgb {

/// A model-selectable memory map implementing the CPU's CpuBus interface.
///
/// The bus does not own its cartridge; it must outlive this object. It
/// integrates the PPU/APU/serial port, OAM DMA, and the implemented CGB
/// memory/timing features. Startup state is initialized to the selected
/// post-boot handoff profile without executing a boot ROM.
class MemoryBus final : public CpuBus {
public:
    enum class Interrupt : std::uint8_t {
        vblank = 0,
        lcd_stat = 1,
        timer = 2,
        serial = 3,
        joypad = 4,
    };

    enum class JoypadButton : std::uint8_t {
        right,
        left,
        up,
        down,
        a,
        b,
        select,
        start,
    };

    /// CGB compatibility mode selects the monochrome-cartridge boot handoff.
    explicit MemoryBus(
        Cartridge& cartridge,
        Model model = Model::dmg,
        bool cgb_compatibility_mode = false,
        CgbRevision cgb_revision = CgbRevision::cgb_abcde
    ) noexcept;

    /// Seed a development handoff before the first CPU step. The PPU offset
    /// is measured from its normal reset state, independently of CPU time.
    void seed_post_boot_timing(
        std::uint16_t divider, std::uint32_t ppu_dots = 0
    ) noexcept;

    [[nodiscard]] std::uint8_t read8(std::uint16_t address) override;
    /// Inspect a byte without driving the CPU's OAM bus.
    [[nodiscard]] std::uint8_t peek8(std::uint16_t address);
    void write8(std::uint16_t address, std::uint8_t value) override;
    void tick(std::uint32_t t_cycles) override;
    [[nodiscard]] std::uint8_t read8_cycle(std::uint16_t address) override;
    void write8_cycle(std::uint16_t address, std::uint8_t value) override;
    [[nodiscard]] std::uint8_t read8_cycle_with_idu(
        std::uint16_t address, std::uint16_t idu_address) override;
    void write8_cycle_with_idu(
        std::uint16_t address, std::uint8_t value,
        std::uint16_t idu_address) override;
    [[nodiscard]] bool handle_stop() override;
    [[nodiscard]] bool double_speed() const noexcept { return double_speed_; }
    [[nodiscard]] std::uint32_t take_stall_cycles() override;
    void set_cpu_halted(bool halted) override;
    [[nodiscard]] std::uint8_t fetch_irq_sample() const noexcept override;
    void idu16(std::uint16_t address) override;
    [[nodiscard]] std::uint8_t read8_with_idu(
        std::uint16_t address, std::uint16_t idu_address) override;
    void write8_with_idu(
        std::uint16_t address, std::uint8_t value,
        std::uint16_t idu_address) override;
    [[nodiscard]] std::span<const std::uint8_t> frame_rgba() const noexcept;
    [[nodiscard]] bool consume_frame_ready() noexcept;
    [[nodiscard]] std::vector<Apu::StereoSample> take_audio_samples();
    [[nodiscard]] std::vector<std::uint8_t> take_serial_output();

    /// Clock one bit of a pending external-clock serial transfer.
    /// Returns true when this edge completes the transfer.
    [[nodiscard]] bool clock_serial_external(bool incoming_bit = true);
    void set_infrared_input(bool light) noexcept { infrared_input_ = light; }
    [[nodiscard]] bool infrared_emitting() const noexcept {
        return model_ == Model::cgb && !cgb_compatibility_mode_ && (io_[0x56] & 1U) != 0;
    }

    /// Set or clear an input button. JOYP reports pressed buttons as zero.
    void set_joypad_button(JoypadButton button, bool pressed) noexcept;

    /// Request one of the five DMG interrupts by setting its IF bit.
    void request_interrupt(Interrupt interrupt) noexcept;

private:
    friend class LocalLinkCable;
    static bool exchange_serial_bit(void* peer, bool outgoing);

    Cartridge& cartridge_;
    Model model_{Model::dmg};
    bool cgb_compatibility_mode_{};
    /// Retained for device-specific post-boot initialization (including APU).
    CgbRevision cgb_revision_{CgbRevision::cgb_abcde};
    bool infrared_input_{};
    Ppu ppu_;
    Apu apu_{};
    SerialPort serial_{};
    MemoryBus* serial_peer_{};
    std::array<std::array<std::uint8_t, 0x1000>, 8> wram_{};
    std::array<std::uint8_t, 0x80> io_{};
    std::array<std::uint8_t, 0x7F> hram_{};
    std::uint8_t interrupt_flags_{};
    std::uint8_t interrupt_enable_{};
    std::uint32_t irq_pin_history_{};
    std::uint8_t joypad_select_{0x00};
    std::uint8_t joypad_buttons_{0xFF};
    std::uint16_t divider_counter_{};
    std::uint8_t timer_counter_{};
    std::uint8_t timer_modulo_{};
    std::uint8_t timer_control_{};
    std::uint8_t timer_reload_delay_{};
    std::uint8_t timer_tima_write_window_{};
    bool timer_reload_cycle_{};
    std::uint8_t wram_bank_{1};
    bool double_speed_{};
    bool speed_prepare_{};
    bool speed_phase_{};
    std::uint8_t hdma_source_high_{};
    std::uint8_t hdma_source_low_{};
    std::uint8_t hdma_destination_high_{};
    std::uint8_t hdma_destination_low_{};
    std::uint16_t hdma_source_{};
    std::uint16_t hdma_destination_{0x8000};
    std::uint8_t hdma_blocks_remaining_{};
    std::uint8_t hdma_bytes_in_block_{};
    std::uint8_t hdma_dot_phase_{};
    std::uint8_t hdma_vram_bank_{};
    std::uint32_t stall_cycles_{};
    bool hdma_active_{};
    bool hdma_hblank_{};
    bool hdma_block_active_{};
    bool cpu_halted_{};
    std::uint16_t dma_source_{};
    std::uint16_t dma_pending_source_{};
    std::uint16_t dma_cycles_{};
    std::uint8_t dma_startup_cycles_{};
    std::uint8_t dma_index_{};
    bool dma_active_{};

    [[nodiscard]] std::uint8_t read8_impl(
        std::uint16_t address, Ppu::OamAccess access);
    void write8_impl(
        std::uint16_t address, std::uint8_t value, Ppu::OamAccess access);
    [[nodiscard]] std::uint8_t read_joypad() const noexcept;
    [[nodiscard]] std::uint8_t read_timer_control() const noexcept;
    [[nodiscard]] bool timer_input() const noexcept;
    void update_timer_input(bool previous_input) noexcept;
    void increment_timer() noexcept;
    void request_ppu_interrupts(std::uint8_t requests) noexcept;
    void update_joypad_interrupt(std::uint8_t previous_lines) noexcept;
    [[nodiscard]] bool dma_blocks_cpu_address(std::uint16_t address) const noexcept;
    [[nodiscard]] std::uint8_t dma_read(std::uint16_t address) const noexcept;
    void tick_oam_dma() noexcept;
    [[nodiscard]] std::uint8_t read8_cycle_impl(
        std::uint16_t address, bool with_idu, std::uint16_t idu_address);
    void write8_cycle_impl(
        std::uint16_t address, std::uint8_t value,
        bool with_idu, std::uint16_t idu_address);
    void advance_t_cycles(std::uint32_t t_cycles);
    void tick_cpu_cycle();
    void tick_base_cycle();
    void tick_hdma() noexcept;
    void start_hdma_block() noexcept;
    void transfer_hdma_byte() noexcept;
    void finish_hdma_block() noexcept;
    [[nodiscard]] std::uint8_t read_hdma_status() const noexcept;
    [[nodiscard]] std::uint8_t wram_read(std::uint16_t address) const noexcept;
    void wram_write(std::uint16_t address, std::uint8_t value) noexcept;
};

} // namespace steamgb
