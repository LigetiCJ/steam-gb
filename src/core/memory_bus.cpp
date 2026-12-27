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

} // namespace

MemoryBus::MemoryBus(Cartridge& cartridge) noexcept : cartridge_(cartridge) {
    io_.fill(0xFF);
}

std::uint8_t MemoryBus::read8(std::uint16_t address) {
    if (dma_active_ && !(address >= 0xFF80U && address <= 0xFFFEU)) {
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
    if (address == kIfAddress) {
        return static_cast<std::uint8_t>(0xE0U | interrupt_flags_);
    }
    if (address >= 0xFF10U && address <= 0xFF3FU) {
        return apu_.read(address);
    }
    if ((address >= 0xFF40U && address <= 0xFF45U) ||
        (address >= 0xFF47U && address <= 0xFF4BU)) {
        return ppu_.read_register(address);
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
    if (dma_active_ && !(address >= 0xFF80U && address <= 0xFFFEU) &&
        address != kDmaAddress) {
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
        timer_counter_ = value;
        timer_reload_delay_ = 0;
        return;
    }
    if (address == kTmaAddress) {
        timer_modulo_ = value;
        return;
    }
    if (address == kTacAddress) {
        const bool previous_input = timer_input();
        timer_control_ = value & 0x07U;
        update_timer_input(previous_input);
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
        dma_source_ = static_cast<std::uint16_t>(value) << 8U;
        dma_cycles_ = 0;
        dma_index_ = 0;
        dma_active_ = true;
        return;
    }
    if ((address >= 0xFF40U && address <= 0xFF45U) ||
        (address >= 0xFF47U && address <= 0xFF4BU)) {
        const auto requests = ppu_.write_register(address, value);
        if ((requests & kVblankInterruptMask) != 0) {
            request_interrupt(Interrupt::vblank);
        }
        if ((requests & kStatInterruptMask) != 0) {
            request_interrupt(Interrupt::lcd_stat);
        }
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
    interrupt_enable_ = value & 0x1FU;
}

void MemoryBus::tick(std::uint32_t t_cycles) {
    cartridge_.tick(t_cycles);
    apu_.tick(t_cycles);
    const auto ppu_requests = ppu_.tick(t_cycles);
    if ((ppu_requests & kVblankInterruptMask) != 0) {
        request_interrupt(Interrupt::vblank);
    }
    if ((ppu_requests & kStatInterruptMask) != 0) {
        request_interrupt(Interrupt::lcd_stat);
    }
    for (std::uint32_t cycle = 0; cycle < t_cycles; ++cycle) {
        if (timer_reload_delay_ != 0) {
            --timer_reload_delay_;
            if (timer_reload_delay_ == 0) {
                timer_counter_ = timer_modulo_;
                request_interrupt(Interrupt::timer);
            }
        }

        const bool previous_input = timer_input();
        ++divider_counter_;
        update_timer_input(previous_input);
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

std::uint8_t MemoryBus::dma_read(std::uint16_t address) const noexcept {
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
