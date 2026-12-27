#include "steamgb/memory_bus.hpp"

namespace steamgb {
namespace {

constexpr std::uint16_t kJoypadAddress = 0xFF00;
constexpr std::uint16_t kDivAddress = 0xFF04;
constexpr std::uint16_t kTimaAddress = 0xFF05;
constexpr std::uint16_t kTmaAddress = 0xFF06;
constexpr std::uint16_t kTacAddress = 0xFF07;
constexpr std::uint16_t kIfAddress = 0xFF0F;
constexpr std::uint16_t kDmaAddress = 0xFF46;
constexpr std::uint8_t kVblankInterruptMask = 0x01;
constexpr std::uint8_t kStatInterruptMask = 0x02;

constexpr bool is_external_bus_address(std::uint16_t address) noexcept {
    return address <= 0x7FFFU ||
           (address >= 0xA000U && address <= 0xFDFFU);
}

constexpr bool is_ppu_register(std::uint16_t address) noexcept {
    return (address >= 0xFF40U && address <= 0xFF45U) ||
           (address >= 0xFF47U && address <= 0xFF4BU);
}

constexpr bool is_ppu_video_address(std::uint16_t address) noexcept {
    return (address >= 0x8000U && address <= 0x9FFFU) ||
           (address >= 0xFE00U && address <= 0xFEFFU);
}

enum class DmaBus : std::uint8_t {
    external,
    video,
    internal,
};

constexpr DmaBus dma_bus_for_address(std::uint16_t address) noexcept {
    if (address <= 0x7FFFU || (address >= 0xA000U && address <= 0xFDFFU)) {
        return DmaBus::external;
    }
    if ((address >= 0x8000U && address <= 0x9FFFU) ||
        (address >= 0xFE00U && address <= 0xFEFFU)) {
        return DmaBus::video;
    }
    return DmaBus::internal;
}

} // namespace

MemoryBus::MemoryBus(Cartridge& cartridge) noexcept : cartridge_(cartridge) {
    io_.fill(0xFF);
    // The CPU starts at $0100 with the boot ROM skipped, so initialize the
    // DMG-visible bus registers to the boot-ROM handoff state as well.
    io_[0x01] = 0x00; // SB
    io_[0x02] = 0x7E; // SC
    // The DIV high byte is $AB at the PC=$0100 handoff, but the divider's
    // low byte is close to rollover. Mooneye boot_div-dmgABCmgb verifies the
    // phase after the entry jump and six-NOP sequence: AC, AD, AD, AE, AF, B1.
    divider_counter_ = 0xABCF;
    interrupt_flags_ = 0x01; // VBlank IF is set at the DMG handoff.
    apu_.reset_dmg_post_boot();
}

std::uint8_t MemoryBus::read8(std::uint16_t address) {
    if (dma_blocks_cpu_address(address)) {
        return 0xFF;
    }
    if (address < 0x8000U || (address >= 0xA000U && address <= 0xBFFFU)) {
        return cartridge_.read(address);
    }
    if (address >= 0x8000U && address <= 0x9FFFU) {
        return ppu_.cpu_read_vram(address);
    }
    if (address >= 0xC000U && address <= 0xDFFFU) {
        return wram_[address - 0xC000U];
    }
    if (address >= 0xE000U && address <= 0xFDFFU) {
        return wram_[address - 0xE000U];
    }
    if (address >= 0xFE00U && address <= 0xFE9FU) {
        return ppu_.cpu_read_oam(address);
    }
    if (address >= 0xFEA0U && address <= 0xFEFFU) {
        return 0xFF;
    }
    if (address == kJoypadAddress) {
        return read_joypad();
    }
    if (address == kDivAddress) {
        return static_cast<std::uint8_t>(divider_counter_ >> 8U);
    }
    if (address == kTimaAddress) {
        return timer_counter_;
    }
    if (address == kTmaAddress) {
        return timer_modulo_;
    }
    if (address == kTacAddress) {
        return read_timer_control();
    }
    if (address == 0xFF03U ||
        (address >= 0xFF08U && address <= 0xFF0EU)) {
        return 0xFF;
    }
    if (address == 0xFF01U || address == 0xFF02U) {
        return serial_.read(address);
    }
    if (address == kIfAddress) {
        return static_cast<std::uint8_t>(0xE0U | interrupt_flags_);
    }
    if (address == 0xFFFFU) {
        return interrupt_enable_;
    }
    if (address == 0xFF1FU) {
        return 0xFF; // Unused NR register; APU's generic register slot is not mapped.
    }
    if (address >= 0xFF10U && address <= 0xFF3FU) {
        return apu_.read(address);
    }
    if ((address >= 0xFF40U && address <= 0xFF45U) ||
        (address >= 0xFF47U && address <= 0xFF4BU)) {
        return ppu_.read_register(address);
    }
    if (address >= 0xFF4CU && address <= 0xFF7FU) {
        return 0xFF;
    }
    if (address >= 0xFF00U && address <= 0xFF7FU) {
        return io_[address - 0xFF00U];
    }
    if (address >= 0xFF80U && address <= 0xFFFEU) {
        return hram_[address - 0xFF80U];
    }
    return static_cast<std::uint8_t>(0xE0U | interrupt_enable_);
}

void MemoryBus::write8(std::uint16_t address, std::uint8_t value) {
    if (dma_blocks_cpu_address(address)) {
        return;
    }
    if (address < 0x8000U || (address >= 0xA000U && address <= 0xBFFFU)) {
        cartridge_.write(address, value);
        return;
    }
    if (address >= 0x8000U && address <= 0x9FFFU) {
        ppu_.cpu_write_vram(address, value);
        return;
    }
    if (address >= 0xC000U && address <= 0xDFFFU) {
        wram_[address - 0xC000U] = value;
        return;
    }
    if (address >= 0xE000U && address <= 0xFDFFU) {
        wram_[address - 0xE000U] = value;
        return;
    }
    if (address >= 0xFE00U && address <= 0xFE9FU) {
        ppu_.cpu_write_oam(address, value);
        return;
    }
    if (address >= 0xFEA0U && address <= 0xFEFFU) {
        return;
    }
    if (address == kJoypadAddress) {
        const auto previous_lines = static_cast<std::uint8_t>(read_joypad() & 0x0FU);
        joypad_select_ = value & 0x30U;
        update_joypad_interrupt(previous_lines);
        return;
    }
    if (address == kDivAddress) {
        const bool previous_input = timer_input();
        divider_counter_ = 0;
        update_timer_input(previous_input);
        return;
    }
    if (address == kTimaAddress) {
        // Delay 4 is the overflow cycle A. A write there cancels the pending
        // transfer and interrupt. The following reload cycle B is locked,
        // including the boundary immediately after the transfer ticked.
        if (timer_reload_cycle_ ||
            (timer_reload_delay_ != 0 && timer_reload_delay_ != 4)) {
            return;
        }
        if (timer_reload_delay_ == 4) {
            timer_reload_delay_ = 0;
        }
        const bool overflow_was_imminent = timer_counter_ == 0xFFU;
        timer_counter_ = value;
        timer_tima_write_window_ =
            overflow_was_imminent ? 4 : 0;
        return;
    }
    if (address == kTmaAddress) {
        timer_modulo_ = value;
        // In cycle B, TMA drives both its register and TIMA's load path. A
        // write in cycle A only changes the value pending for the load.
        if (timer_reload_cycle_ ||
            (timer_reload_delay_ != 0 && timer_reload_delay_ != 4)) {
            timer_counter_ = value;
        }
        return;
    }
    if (address == kTacAddress) {
        const bool previous_input = timer_input();
        timer_control_ = value & 0x07U;
        update_timer_input(previous_input);
        return;
    }
    if (address == 0xFF03U ||
        (address >= 0xFF08U && address <= 0xFF0EU)) {
        return;
    }
    if (address == 0xFF01U || address == 0xFF02U) {
        serial_.write(address, value, divider_counter_);
        return;
    }
    if (address == kIfAddress) {
        interrupt_flags_ = value & 0x1FU;
        return;
    }
    if (address >= 0xFF10U && address <= 0xFF3FU) {
        apu_.write(address, value);
        return;
    }
    if (address == kDmaAddress) {
        io_[address - 0xFF00U] = value;
        // Mooneye upstream acceptance/oam_dma_start.s observes the fresh-
        // transfer sequence as: FF46 write, one M-cycle with OAM accessible,
        // then DMA starts. Keep the old transfer/source live for the same
        // delay when a transfer is restarted.
        dma_pending_source_ = static_cast<std::uint16_t>(value) << 8U;
        dma_startup_cycles_ = 8;
        return;
    }
    if ((address >= 0xFF40U && address <= 0xFF45U) ||
        (address >= 0xFF47U && address <= 0xFF4BU)) {
        request_ppu_interrupts(ppu_.write_register(address, value));
        return;
    }
    if (address >= 0xFF4CU && address <= 0xFF7FU) {
        return;
    }
    if (address >= 0xFF00U && address <= 0xFF7FU) {
        io_[address - 0xFF00U] = value;
        return;
    }
    if (address >= 0xFF80U && address <= 0xFFFEU) {
        hram_[address - 0xFF80U] = value;
        return;
    }
    interrupt_enable_ = value;
}

void MemoryBus::request_ppu_interrupts(std::uint8_t requests) noexcept {
    if ((requests & kVblankInterruptMask) != 0) {
        request_interrupt(Interrupt::vblank);
    }
    if ((requests & kStatInterruptMask) != 0) {
        request_interrupt(Interrupt::lcd_stat);
    }
}

void MemoryBus::tick(std::uint32_t t_cycles) {
    // CPU bus writes precede their four-T-cycle advance. Keep the reload-cycle
    // indication available to the next bus operation, then expire it here.
    timer_reload_cycle_ = false;
    advance_t_cycles(t_cycles);
}

std::uint8_t MemoryBus::read8_cycle(std::uint16_t address) {
    return read8_cycle_impl(address, false, 0);
}

void MemoryBus::write8_cycle(std::uint16_t address, std::uint8_t value) {
    write8_cycle_impl(address, value, false, 0);
}

std::uint8_t MemoryBus::read8_cycle_with_idu(
    std::uint16_t address, std::uint16_t idu_address) {
    return read8_cycle_impl(address, true, idu_address);
}

void MemoryBus::write8_cycle_with_idu(
    std::uint16_t address, std::uint8_t value, std::uint16_t idu_address) {
    write8_cycle_impl(address, value, true, idu_address);
}

std::uint8_t MemoryBus::read8_cycle_impl(
    std::uint16_t address, bool with_idu, std::uint16_t idu_address) {
    const auto access = [&]() {
        return with_idu ? read8_with_idu(address, idu_address) : read8(address);
    };

    if (address == 0xFF41U) {
        const auto context = ppu_.begin_status_read();
        timer_reload_cycle_ = false;
        advance_t_cycles(4);
        if (with_idu) {
            idu16(idu_address);
        }
        return ppu_.read_status(context);
    }

    // External-bus reads sample at T3R (DMG-CPU B traces:
    // https://iceboy.a-singer.de/doc/mem_patterns.html). At whole-T device
    // resolution, the state immediately before that edge follows two T advances.
    if (is_external_bus_address(address)) {
        timer_reload_cycle_ = false;
        advance_t_cycles(2);
        const auto value = access();
        advance_t_cycles(2);
        return value;
    }

    if (is_ppu_video_address(address)) {
        // Read locks engage on the PPU mode edge. When that edge coincides
        // with video-bus T3R, resolve the device edge before the CPU sample:
        // https://ajoneil.github.io/dmg-timing-spec/oam-vram-access/read-locks.html
        timer_reload_cycle_ = false;
        advance_t_cycles(3);
        const auto value = access();
        advance_t_cycles(1);
        return value;
    }

    // FF40-FF4B are driven combinationally by PPU state and sampled by the
    // CPU's data_phase at the M-cycle boundary (end of T4):
    // https://ajoneil.github.io/dmg-timing-spec/registers/reads.html
    if (is_ppu_register(address)) {
        timer_reload_cycle_ = false;
        advance_t_cycles(4);
        return access();
    }

    // Keep all other address domains on the legacy access-before-tick phase.
    const auto value = access();
    tick(4);
    return value;
}

void MemoryBus::write8_cycle_impl(
    std::uint16_t address, std::uint8_t value,
    bool with_idu, std::uint16_t idu_address) {
    const auto access = [&]() {
        if (with_idu) {
            write8_with_idu(address, value, idu_address);
        } else {
            write8(address, value);
        }
    };

    if (address >= 0xFE00U && address <= 0xFE9FU) {
        const auto context = ppu_.begin_cpu_oam_write();
        timer_reload_cycle_ = false;
        advance_t_cycles(3);
        // Resolve DMA bus ownership at the write strobe before allowing the
        // PPU's context-sensitive mode-2-to-3 permit check to commit the byte.
        if (!dma_blocks_cpu_address(address)) {
            if (with_idu) {
                idu16(idu_address);
            }
            ppu_.cpu_write_oam(address, value, context);
        }
        advance_t_cycles(1);
        return;
    }

    if (is_ppu_register(address)) {
        timer_reload_cycle_ = false;
        advance_t_cycles(3);
        if (!dma_blocks_cpu_address(address)) {
            if (with_idu) {
                idu16(idu_address);
            }
            request_ppu_interrupts(ppu_.cpu_write_register(address, value));
        }
        advance_t_cycles(1);
        return;
    }

    // Video-memory writes use the measured T4F end of the write interval;
    // sample after three T advances and finish the last T:
    // https://iceboy.a-singer.de/doc/mem_patterns.html
    if (is_ppu_video_address(address)) {
        timer_reload_cycle_ = false;
        advance_t_cycles(3);
        access();
        advance_t_cycles(1);
        return;
    }

    // Timer, DMA, APU, serial, and other writes retain the legacy phase.
    access();
    tick(4);
}

void MemoryBus::advance_t_cycles(std::uint32_t t_cycles) {
    for (std::uint32_t cycle = 0; cycle < t_cycles; ++cycle) {
        cartridge_.tick(1);
        apu_.tick(1);
        if (serial_.tick(1)) {
            request_interrupt(Interrupt::serial);
        }
        const auto ppu_requests = ppu_.tick(1);
        if ((ppu_requests & kVblankInterruptMask) != 0) {
            request_interrupt(Interrupt::vblank);
        }
        if ((ppu_requests & kStatInterruptMask) != 0) {
            request_interrupt(Interrupt::lcd_stat);
        }

        if (timer_reload_delay_ != 0) {
            --timer_reload_delay_;
            if (timer_reload_delay_ == 0) {
                timer_counter_ = timer_modulo_;
                request_interrupt(Interrupt::timer);
                timer_reload_cycle_ = true;
            }
        }

        const bool previous_input = timer_input();
        ++divider_counter_;
        update_timer_input(previous_input);
        if (timer_tima_write_window_ != 0) {
            --timer_tima_write_window_;
        }
        tick_oam_dma();
    }
}

std::span<const std::uint8_t> MemoryBus::frame_rgba() const noexcept {
    return ppu_.frame_rgba();
}

bool MemoryBus::consume_frame_ready() noexcept {
    return ppu_.consume_frame_ready();
}

std::vector<Apu::StereoSample> MemoryBus::take_audio_samples() {
    return apu_.take_samples();
}

std::vector<std::uint8_t> MemoryBus::take_serial_output() {
    return serial_.take_output();
}

bool MemoryBus::clock_serial_external(bool incoming_bit) {
    if (!serial_.clock_external(incoming_bit)) {
        return false;
    }
    request_interrupt(Interrupt::serial);
    return true;
}

void MemoryBus::set_joypad_button(JoypadButton button, bool pressed) noexcept {
    const auto previous_lines = static_cast<std::uint8_t>(read_joypad() & 0x0FU);
    std::uint8_t bit = 0;
    switch (button) {
    case JoypadButton::right:
    case JoypadButton::a:
        bit = 0;
        break;
    case JoypadButton::left:
    case JoypadButton::b:
        bit = 1;
        break;
    case JoypadButton::up:
    case JoypadButton::select:
        bit = 2;
        break;
    case JoypadButton::down:
    case JoypadButton::start:
        bit = 3;
        break;
    }

    const bool is_direction = button == JoypadButton::right ||
        button == JoypadButton::left || button == JoypadButton::up ||
        button == JoypadButton::down;
    if (!is_direction) {
        bit = static_cast<std::uint8_t>(bit + 4U);
    }
    const auto mask = static_cast<std::uint8_t>(1U << bit);
    const bool selected = is_direction
        ? (joypad_select_ & 0x10U) == 0
        : (joypad_select_ & 0x20U) == 0;
    if (pressed) {
        joypad_buttons_ &= static_cast<std::uint8_t>(~mask);
    } else {
        joypad_buttons_ |= mask;
    }
    if (selected) {
        update_joypad_interrupt(previous_lines);
    }
}

void MemoryBus::request_interrupt(Interrupt interrupt) noexcept {
    interrupt_flags_ |= static_cast<std::uint8_t>(
        1U << static_cast<std::uint8_t>(interrupt)
    );
}

std::uint8_t MemoryBus::read_joypad() const noexcept {
    std::uint8_t lines = 0x0F;
    if ((joypad_select_ & 0x10U) == 0) {
        lines &= joypad_buttons_ & 0x0FU;
    }
    if ((joypad_select_ & 0x20U) == 0) {
        lines &= (joypad_buttons_ >> 4U) & 0x0FU;
    }
    return static_cast<std::uint8_t>(0xC0U | joypad_select_ | lines);
}

std::uint8_t MemoryBus::read_timer_control() const noexcept {
    return static_cast<std::uint8_t>(0xF8U | timer_control_);
}

bool MemoryBus::timer_input() const noexcept {
    if ((timer_control_ & 0x04U) == 0) {
        return false;
    }
    constexpr std::array<std::uint8_t, 4> kDividerBits{9, 3, 5, 7};
    const auto bit = kDividerBits[timer_control_ & 0x03U];
    return ((divider_counter_ >> bit) & 0x01U) != 0;
}

void MemoryBus::update_timer_input(bool previous_input) noexcept {
    if (previous_input && !timer_input()) {
        increment_timer();
    }
}

void MemoryBus::increment_timer() noexcept {
    if (timer_reload_delay_ != 0) {
        return;
    }
    if (timer_tima_write_window_ != 0) {
        // A TIMA write in overflow cycle A prevents the old 0xFF value from
        // overflowing. A non-overflowing timer edge still increments the
        // newly written value.
        timer_tima_write_window_ = 0;
        if (timer_counter_ == 0xFFU) {
            return;
        }
    }
    ++timer_counter_;
    if (timer_counter_ == 0) {
        timer_reload_delay_ = 4;
    }
}

void MemoryBus::update_joypad_interrupt(std::uint8_t previous_lines) noexcept {
    const auto current_lines = static_cast<std::uint8_t>(read_joypad() & 0x0FU);
    if ((previous_lines & static_cast<std::uint8_t>(~current_lines) & 0x0FU) != 0) {
        request_interrupt(Interrupt::joypad);
    }
}

bool MemoryBus::dma_blocks_cpu_address(std::uint16_t address) const noexcept {
    if (!dma_active_) {
        return false;
    }

    // OAM DMA always occupies the video bus (VRAM/OAM). When its source is on
    // the external bus, it occupies that bus too; unrelated CPU accesses,
    // including internal I/O/IE accesses, can proceed. This matches the
    // two-bus conflict model reported by Mooneye's maintainer (Gekkio,
    // https://github.com/Gekkio/mooneye-gb/issues/39#issuecomment-265953981)
    // and probed by upstream acceptance/call_timing.s plus the local symbols
    // (acceptance/call_timing.sym). Pan Docs' OAM_DMA_Transfer section gives
    // HRAM as the safe access rule, but does not describe these exceptions.
    //
    // Pan Docs documents source pages $00-$DF. For those supported pages the
    // source is either external or video; the latter is already blocked by
    // the destination's video-bus use. Arbitration for out-of-range source
    // pages is not documented, so they do not claim an additional bus here.
    const auto address_bus = dma_bus_for_address(address);
    if (address_bus == DmaBus::video) {
        return true;
    }
    const bool source_uses_external_bus =
        dma_source_ <= 0x7FFFU ||
        (dma_source_ >= 0xA000U && dma_source_ <= 0xDFFFU);
    return source_uses_external_bus && address_bus == DmaBus::external;
}

std::uint8_t MemoryBus::dma_read(std::uint16_t address) const noexcept {
    // Mooneye's DMG-verified sources-GS case checks only the 160-byte DMA
    // window of $FE/$FF and observes the corresponding $DE/$DF WRAM bytes.
    // Do not generalize this into behavior for other undocumented addresses.
    if (address >= 0xFE00U && address <= 0xFF9FU) {
        address = static_cast<std::uint16_t>(address - 0x2000U);
    }
    if (address < 0x8000U || (address >= 0xA000U && address <= 0xBFFFU)) {
        return cartridge_.read(address);
    }
    if (address >= 0x8000U && address <= 0x9FFFU) {
        return ppu_.dma_read_vram(address);
    }
    if (address >= 0xC000U && address <= 0xDFFFU) {
        return wram_[address - 0xC000U];
    }
    if (address >= 0xE000U && address <= 0xFDFFU) {
        return wram_[address - 0xE000U];
    }
    return 0xFF;
}

void MemoryBus::tick_oam_dma() noexcept {
    if (dma_startup_cycles_ != 0) {
        --dma_startup_cycles_;
        if (dma_startup_cycles_ == 0) {
            dma_source_ = dma_pending_source_;
            dma_cycles_ = 0;
            dma_index_ = 0;
            dma_active_ = true;
            return;
        }
    }
    if (!dma_active_) {
        return;
    }
    ++dma_cycles_;
    if ((dma_cycles_ & 0x03U) != 0) {
        return;
    }
    ppu_.dma_write_oam(
        dma_index_,
        dma_read(static_cast<std::uint16_t>(dma_source_ + dma_index_))
    );
    ++dma_index_;
    if (dma_index_ >= 0xA0U) {
        dma_active_ = false;
    }
}

} // namespace steamgb
