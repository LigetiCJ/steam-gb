// SPDX-License-Identifier: Apache-2.0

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
constexpr std::uint16_t kKey1Address = 0xFF4D;
constexpr std::uint16_t kHdma1Address = 0xFF51;
constexpr std::uint16_t kHdma5Address = 0xFF55;
constexpr std::uint16_t kSvbkAddress = 0xFF70;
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

MemoryBus::MemoryBus(
    Cartridge& cartridge,
    Model model,
    bool cgb_compatibility_mode,
    CgbRevision cgb_revision
) noexcept
    : cartridge_(cartridge),
      model_(model),
      cgb_compatibility_mode_(model == Model::cgb && cgb_compatibility_mode),
      cgb_revision_(cgb_revision),
      ppu_(model, cgb_compatibility_mode_, cgb_revision),
      apu_(
          Apu::kDefaultSampleRate,
          model == Model::cgb ? Apu::HardwareMode::cgb : Apu::HardwareMode::dmg
      ) {
    io_.fill(0xFF);
    // Initialize the visible bus state for the selected post-boot profile.
    // Seed the revision-specific CGB DIV phase observed by the corresponding
    // Mooneye post-boot probe. The boot-ROM duration remains header/input
    // dependent for arbitrary cartridges.
    io_[0x01] = 0x00; // SB
    io_[0x46] = model_ == Model::cgb ? 0x00 : 0xFF; // DMA
    if (model_ == Model::cgb) {
        joypad_select_ = 0x30;
        // Mooneye boot_div-cgbABCDE performs its first FF04 read after
        // 34 completed M-cycles from PC=$0100 (NOP + JP + 27 NOPs + the two
        // LDH fetch cycles); it expects $27. CGB0 uses 24 NOPs and expects
        // $29 after 31 completed M-cycles. The bus samples reads before
        // advancing the current M-cycle, so the corresponding raw phases are
        // $2678 and $2884. The boot duration is header/input-dependent for
        // arbitrary cartridges.
        divider_counter_ = cgb_revision_ == CgbRevision::cgb0
            ? 0x2884U : 0x2678U;
        serial_.reset_post_boot(!cgb_compatibility_mode_);
        if (cgb_compatibility_mode_) {
            // The monochrome-game CGB boot path leaves these palette indices
            // at the values observed by Mooneye boot_hwio-C.
            ppu_.write_cgb_register(0xFF68U, 0xC8U);
            ppu_.write_cgb_register(0xFF6AU, 0x90U);
        }
        io_[0x56] = 0x3E;
        io_[0x72] = 0x00;
        io_[0x73] = 0x00;
        io_[0x74] = 0x00;
        io_[0x75] = 0x00;
        hdma_source_high_ = 0xFF;
        hdma_source_low_ = 0xF0;
        hdma_destination_high_ = 0x1F;
        hdma_destination_low_ = 0xF0;
    } else {
        // The DIV high byte is $AB at the DMG handoff; its lower phase is
        // selected to match the DMG-ABC startup probes.
        divider_counter_ = 0xABCF;
        serial_.reset_post_boot(false);
    }
    interrupt_flags_ = 0x01; // VBlank IF is set at the DMG handoff.
    if (model_ == Model::cgb) {
        apu_.reset_cgb_post_boot(cgb_revision_, cgb_compatibility_mode_);
    } else {
        apu_.reset_dmg_post_boot();
    }
}

void MemoryBus::seed_post_boot_timing(
    std::uint16_t divider, std::uint32_t ppu_dots
) noexcept {
    divider_counter_ = divider;
    if (ppu_dots != 0) {
        (void)ppu_.tick(ppu_dots);
        (void)ppu_.consume_frame_ready();
    }
}

std::uint8_t MemoryBus::read8(std::uint16_t address) {
    return read8_impl(address, Ppu::OamAccess::read);
}

std::uint8_t MemoryBus::peek8(std::uint16_t address) {
    return read8_impl(address, Ppu::OamAccess::none);
}

std::uint8_t MemoryBus::read8_impl(
    std::uint16_t address, Ppu::OamAccess access) {
    if (dma_blocks_cpu_address(address)) {
        return 0xFF;
    }
    if (address >= 0xFE00U && address <= 0xFEFFU) {
        ppu_.cpu_oam_bus_access(access);
    }
    if (address < 0x8000U || (address >= 0xA000U && address <= 0xBFFFU)) {
        return cartridge_.read(address);
    }
    if (address >= 0x8000U && address <= 0x9FFFU) {
        return ppu_.cpu_read_vram(address);
    }
    if (address >= 0xC000U && address <= 0xDFFFU) {
        return wram_read(address);
    }
    if (address >= 0xE000U && address <= 0xFDFFU) {
        return wram_read(static_cast<std::uint16_t>(address - 0x2000U));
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
    if (model_ == Model::cgb &&
        (address == 0xFF76U || address == 0xFF77U)) {
        return address == 0xFF76U ? apu_.pcm12() : apu_.pcm34();
    }
    if (address >= 0xFF10U && address <= 0xFF3FU) {
        return apu_.read(address);
    }
    if ((address >= 0xFF40U && address <= 0xFF45U) ||
        (address >= 0xFF47U && address <= 0xFF4BU)) {
        return ppu_.read_register(address);
    }
    if (address == 0xFF4FU || (address >= 0xFF68U && address <= 0xFF6CU)) {
        if (model_ != Model::cgb ||
            (cgb_compatibility_mode_ &&
             (address == 0xFF69U || address == 0xFF6BU ||
              address == 0xFF6CU))) {
            return 0xFFU;
        }
        return ppu_.read_cgb_register(address);
    }
    if (address == kKey1Address) {
        return model_ == Model::cgb && !cgb_compatibility_mode_
            ? static_cast<std::uint8_t>(0x7EU | (double_speed_ ? 0x80U : 0U) |
                                        (speed_prepare_ ? 0x01U : 0U))
            : 0xFFU;
    }
    if (address == kSvbkAddress) {
        return model_ == Model::cgb && !cgb_compatibility_mode_
            ? static_cast<std::uint8_t>(0xF8U | wram_bank_)
            : 0xFFU;
    }
    if (address == 0xFF56U) {
        if (model_ != Model::cgb || cgb_compatibility_mode_) return 0xFFU;
        const auto control = io_[0x56];
        const bool detects_light = (control & 0xC0U) == 0xC0U &&
                                   (infrared_input_ || infrared_emitting());
        return static_cast<std::uint8_t>(detects_light ? control & ~2U : control);
    }
    if (address >= 0xFF72U && address <= 0xFF75U && model_ == Model::cgb) {
        if (address == 0xFF74U && cgb_compatibility_mode_) {
            return 0xFFU;
        }
        if (address == 0xFF75U) {
            return static_cast<std::uint8_t>(0x8FU | (io_[0x75] & 0x70U));
        }
        return io_[address - 0xFF00U];
    }
    if (model_ == Model::cgb && address >= kHdma1Address &&
        address <= kHdma5Address && !cgb_compatibility_mode_) {
        switch (address) {
        case 0xFF51: return hdma_source_high_;
        case 0xFF52: return static_cast<std::uint8_t>(0x0FU | hdma_source_low_);
        case 0xFF53: return static_cast<std::uint8_t>(0xE0U | hdma_destination_high_);
        case 0xFF54: return static_cast<std::uint8_t>(0x0FU | hdma_destination_low_);
        case 0xFF55: return read_hdma_status();
        default: break;
        }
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
    write8_impl(address, value, Ppu::OamAccess::write);
}

void MemoryBus::write8_impl(
    std::uint16_t address, std::uint8_t value, Ppu::OamAccess access) {
    if (dma_blocks_cpu_address(address)) {
        return;
    }
    if (address >= 0xFE00U && address <= 0xFEFFU) {
        ppu_.cpu_oam_bus_access(access);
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
        wram_write(address, value);
        return;
    }
    if (address >= 0xE000U && address <= 0xFDFFU) {
        wram_write(static_cast<std::uint16_t>(address - 0x2000U), value);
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
    if (address == kKey1Address) {
        if (model_ == Model::cgb && !cgb_compatibility_mode_) {
            speed_prepare_ = (value & 0x01U) != 0;
        }
        return;
    }
    if (address == kSvbkAddress) {
        if (model_ == Model::cgb && !cgb_compatibility_mode_) {
            wram_bank_ = value & 0x07U;
        }
        return;
    }
    if (model_ == Model::cgb && address >= kHdma1Address &&
        address <= kHdma5Address && !cgb_compatibility_mode_) {
        switch (address) {
        case 0xFF51:
            if (!hdma_active_) hdma_source_high_ = value;
            break;
        case 0xFF52:
            if (!hdma_active_) hdma_source_low_ = value & 0xF0U;
            break;
        case 0xFF53:
            if (!hdma_active_) hdma_destination_high_ = value & 0x1FU;
            break;
        case 0xFF54:
            if (!hdma_active_) hdma_destination_low_ = value & 0xF0U;
            break;
        case 0xFF55:
            if (hdma_active_) {
                if (hdma_hblank_ && (value & 0x80U) == 0) {
                    hdma_active_ = false;
                    hdma_block_active_ = false;
                }
                break;
            }
            hdma_source_ = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(hdma_source_high_) << 8U) |
                hdma_source_low_);
            hdma_destination_ = static_cast<std::uint16_t>(
                0x8000U |
                ((static_cast<std::uint16_t>(hdma_destination_high_) << 8U |
                  hdma_destination_low_) & 0x1FF0U));
            hdma_blocks_remaining_ = static_cast<std::uint8_t>((value & 0x7FU) + 1U);
            hdma_hblank_ = (value & 0x80U) != 0 &&
                (ppu_.read_register(0xFF40U) & 0x80U) != 0;
            hdma_active_ = true;
            hdma_vram_bank_ = static_cast<std::uint8_t>(
                ppu_.read_cgb_register(0xFF4FU) & 0x01U);
            hdma_bytes_in_block_ = 0;
            hdma_dot_phase_ = 0;
            hdma_block_active_ = !hdma_hblank_;
            if (hdma_hblank_ && ppu_.in_hblank()) {
                start_hdma_block();
            }
            break;
        default:
            break;
        }
        return;
    }
    if (address == 0xFF56U && model_ == Model::cgb &&
        !cgb_compatibility_mode_) {
        io_[address - 0xFF00U] = static_cast<std::uint8_t>(
            (value & 0xC1U) | 0x3EU
        );
        return;
    }
    if (address >= 0xFF72U && address <= 0xFF75U && model_ == Model::cgb) {
        if (address == 0xFF74U && cgb_compatibility_mode_) {
            return;
        }
        io_[address - 0xFF00U] = address == 0xFF75U
            ? static_cast<std::uint8_t>(value & 0x70U) : value;
        return;
    }
    if ((address >= 0xFF40U && address <= 0xFF45U) ||
        (address >= 0xFF47U && address <= 0xFF4BU)) {
        request_ppu_interrupts(ppu_.write_register(address, value));
        return;
    }
    if (address == 0xFF4FU || (address >= 0xFF68U && address <= 0xFF6CU)) {
        if (model_ == Model::cgb && !cgb_compatibility_mode_) {
            ppu_.write_cgb_register(address, value);
        }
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

void MemoryBus::idu16(std::uint16_t address) {
    if (!dma_active_ && address >= 0xFE00U && address <= 0xFEFFU) {
        ppu_.cpu_oam_bus_access(Ppu::OamAccess::write);
    }
}

std::uint8_t MemoryBus::read8_with_idu(
    std::uint16_t address, std::uint16_t idu_address) {
    const bool memory_oam = address >= 0xFE00U && address <= 0xFEFFU;
    const bool idu_oam = idu_address >= 0xFE00U && idu_address <= 0xFEFFU;
    if (idu_oam && !memory_oam) {
        ppu_.cpu_oam_bus_access(Ppu::OamAccess::write);
    }
    const auto access = memory_oam
        ? (idu_oam ? Ppu::OamAccess::read_write : Ppu::OamAccess::read)
        : Ppu::OamAccess::none;
    return read8_impl(address, access);
}

void MemoryBus::write8_with_idu(
    std::uint16_t address, std::uint8_t value, std::uint16_t idu_address) {
    const bool memory_oam = address >= 0xFE00U && address <= 0xFEFFU;
    const bool idu_oam = idu_address >= 0xFE00U && idu_address <= 0xFEFFU;
    if (idu_oam && !memory_oam) {
        ppu_.cpu_oam_bus_access(Ppu::OamAccess::write);
    }
    const auto access = memory_oam
        ? Ppu::OamAccess::write : Ppu::OamAccess::none;
    write8_impl(address, value, access);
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
        if (address >= 0xFE00U) {
            // CPU data is sampled before the OAM scan row is latched.
            // Corruption affects the row selected at M-cycle completion.
            const bool owned = !dma_blocks_cpu_address(address);
            const auto value = read8_impl(address, Ppu::OamAccess::none);
            advance_t_cycles(1);
            if (owned) {
                const bool combined = with_idu && (idu_address >> 8) == 0xFE;
                ppu_.cpu_oam_bus_access(combined ? Ppu::OamAccess::read_write
                                                : Ppu::OamAccess::read);
            }
            return value;
        }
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

    if (address >= 0xFE00U && address <= 0xFEFFU) {
        const auto context = ppu_.begin_cpu_oam_write();
        timer_reload_cycle_ = false;
        advance_t_cycles(3);
        // Resolve DMA bus ownership at the write strobe before allowing the
        // PPU's context-sensitive mode-2-to-3 permit check to commit the byte.
        const bool owned = !dma_blocks_cpu_address(address);
        if (owned) {
            ppu_.cpu_write_oam(address, value, context);
        }
        advance_t_cycles(1);
        if (owned) ppu_.cpu_oam_bus_access(Ppu::OamAccess::write);
        return;
    }

    if (is_ppu_register(address)) {
        timer_reload_cycle_ = false;
        const bool cgb_c_single_speed = model_ == Model::cgb &&
            cgb_revision_ == CgbRevision::cgb_abcde && !double_speed_;
        const bool cgb_palette_write = address >= 0xFF47U && address <= 0xFF49U;
        // In normal-speed CGB-C the palette and WX latches update at
        // the end of the M-cycle. The LCDC tile-address selector responds
        // earlier than the other bits of LCDC.
        const auto before_write = cgb_c_single_speed && (cgb_palette_write || address == 0xFF4BU)
            ? 4U : 3U;
        if (cgb_c_single_speed && address == 0xFF40U &&
            ((ppu_.read_register(address) ^ value) & 0x10U) != 0) {
            advance_t_cycles(2);
            if (!dma_blocks_cpu_address(address)) {
                const auto lcdc = ppu_.read_register(address);
                request_ppu_interrupts(ppu_.cpu_write_register(address,
                    static_cast<std::uint8_t>((lcdc & ~0x10U) | (value & 0x10U))));
            }
            advance_t_cycles(1);
        } else {
            advance_t_cycles(before_write);
        }
        if (!dma_blocks_cpu_address(address)) {
            if (with_idu) {
                idu16(idu_address);
            }
            request_ppu_interrupts(ppu_.cpu_write_register(address, value));
        }
        advance_t_cycles(4U - before_write);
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
        tick_cpu_cycle();
    }
    while (hdma_block_active_) {
        tick_cpu_cycle();
        ++stall_cycles_;
    }
}

bool MemoryBus::handle_stop() {
    if (model_ != Model::cgb || !speed_prepare_) {
        return false;
    }
    const bool previous_input = timer_input();
    divider_counter_ = 0;
    update_timer_input(previous_input);
    double_speed_ = !double_speed_;
    speed_prepare_ = false;
    speed_phase_ = false;
    return true;
}

std::uint32_t MemoryBus::take_stall_cycles() {
    const auto cycles = stall_cycles_;
    stall_cycles_ = 0;
    return cycles;
}

std::uint8_t MemoryBus::fetch_irq_sample() const noexcept {
    // On a DMG M-cycle boundary, the T2 sample is two dots old.
    return model_ == Model::dmg ? static_cast<std::uint8_t>(irq_pin_history_ >> 16) : 0;
}

void MemoryBus::set_cpu_halted(bool halted) {
    cpu_halted_ = halted;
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

bool MemoryBus::exchange_serial_bit(void* peer, bool outgoing) {
    if (!peer) return true;
    auto& other = *static_cast<MemoryBus*>(peer);
    const bool incoming = other.serial_.external_output_bit();
    (void)other.clock_serial_external(outgoing);
    return incoming;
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
        return wram_read(address);
    }
    if (address >= 0xE000U && address <= 0xFDFFU) {
        return wram_read(static_cast<std::uint16_t>(address - 0x2000U));
    }
    return 0xFF;
}

void MemoryBus::tick_cpu_cycle() {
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
    if (serial_.tick(1, &MemoryBus::exchange_serial_bit, serial_peer_)) {
        request_interrupt(Interrupt::serial);
    }

    if (!double_speed_) {
        tick_base_cycle();
    } else {
        speed_phase_ = !speed_phase_;
        if (!speed_phase_) {
            tick_base_cycle();
        }
    }
    // OAM DMA takes 160 CPU machine cycles at either CPU speed.
    tick_oam_dma();
    if (model_ == Model::dmg) {
        irq_pin_history_ = (irq_pin_history_ << 8U) |
            (interrupt_enable_ & interrupt_flags_);
    }
}

void MemoryBus::tick_base_cycle() {
    cartridge_.tick(1, double_speed_);
    apu_.tick(1);
    const auto previous_mode = ppu_.mode();
    const auto ppu_requests = ppu_.tick(1);
    if ((ppu_requests & kVblankInterruptMask) != 0) {
        request_interrupt(Interrupt::vblank);
    }
    if ((ppu_requests & kStatInterruptMask) != 0) {
        request_interrupt(Interrupt::lcd_stat);
    }
    const auto current_mode = ppu_.mode();
    if (hdma_active_ && hdma_hblank_ && !cpu_halted_ &&
        (ppu_.read_register(0xFF40U) & 0x80U) != 0 &&
        previous_mode != 0 && current_mode == 0) {
        start_hdma_block();
    }
    tick_hdma();
}

void MemoryBus::tick_hdma() noexcept {
    if (!hdma_block_active_) {
        return;
    }
    hdma_dot_phase_ = static_cast<std::uint8_t>(hdma_dot_phase_ + 1U);
    if (hdma_dot_phase_ < 2U) {
        return;
    }
    hdma_dot_phase_ = 0;
    transfer_hdma_byte();
}

void MemoryBus::start_hdma_block() noexcept {
    if (!hdma_active_ || hdma_block_active_ || cpu_halted_) {
        return;
    }
    hdma_block_active_ = true;
    hdma_bytes_in_block_ = 0;
    hdma_dot_phase_ = 0;
}

void MemoryBus::transfer_hdma_byte() noexcept {
    const auto value = dma_read(hdma_source_);
    ppu_.dma_write_vram(hdma_vram_bank_, hdma_destination_, value);
    hdma_source_ = static_cast<std::uint16_t>(hdma_source_ + 1U);
    hdma_destination_ = static_cast<std::uint16_t>(
        0x8000U | ((hdma_destination_ + 1U) & 0x1FFFU));
    ++hdma_bytes_in_block_;
    if (hdma_bytes_in_block_ == 16U) {
        finish_hdma_block();
    }
}

void MemoryBus::finish_hdma_block() noexcept {
    hdma_block_active_ = false;
    if (hdma_blocks_remaining_ != 0) {
        --hdma_blocks_remaining_;
    }
    hdma_source_high_ = static_cast<std::uint8_t>(hdma_source_ >> 8U);
    hdma_source_low_ = static_cast<std::uint8_t>(hdma_source_ & 0xF0U);
    const auto destination = static_cast<std::uint16_t>(hdma_destination_ - 0x8000U);
    hdma_destination_high_ = static_cast<std::uint8_t>((destination >> 8U) & 0x1FU);
    hdma_destination_low_ = static_cast<std::uint8_t>(destination & 0xF0U);
    if (hdma_blocks_remaining_ == 0) {
        hdma_active_ = false;
        hdma_hblank_ = false;
    } else if (!hdma_hblank_) {
        start_hdma_block();
    }
}

std::uint8_t MemoryBus::read_hdma_status() const noexcept {
    const auto remaining = hdma_blocks_remaining_ == 0
        ? 0x7FU : static_cast<unsigned>(hdma_blocks_remaining_ - 1U);
    return static_cast<std::uint8_t>(
        (hdma_active_ ? 0U : 0x80U) | (remaining & 0x7FU));
}

std::uint8_t MemoryBus::wram_read(std::uint16_t address) const noexcept {
    if (address < 0xC000U || address > 0xDFFFU) {
        return 0xFF;
    }
    const auto offset = static_cast<std::size_t>(address & 0x0FFFU);
    if (address < 0xD000U) {
        return wram_[0][offset];
    }
    if (model_ != Model::cgb) {
        return wram_[1][offset];
    }
    const auto bank = wram_bank_ == 0 ? 1U : wram_bank_;
    return wram_[bank][offset];
}

void MemoryBus::wram_write(std::uint16_t address, std::uint8_t value) noexcept {
    if (address < 0xC000U || address > 0xDFFFU) {
        return;
    }
    const auto offset = static_cast<std::size_t>(address & 0x0FFFU);
    if (address < 0xD000U) {
        wram_[0][offset] = value;
    } else if (model_ != Model::cgb) {
        wram_[1][offset] = value;
    } else {
        const auto bank = wram_bank_ == 0 ? 1U : wram_bank_;
        wram_[bank][offset] = value;
    }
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
