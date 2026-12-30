// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>

namespace steamgb {

class CpuBus {
public:
    virtual ~CpuBus() = default;
    [[nodiscard]] virtual std::uint8_t read8(std::uint16_t address) = 0;
    virtual void write8(std::uint16_t address, std::uint8_t value) = 0;
    virtual void tick(std::uint32_t t_cycles) = 0;

    /// Report a 16-bit increment/decrement-unit address. Buses without
    /// model-specific IDU behavior may ignore it.
    virtual void idu16(std::uint16_t address) { (void)address; }

    /// Combine an IDU address event with a memory access. Simple buses retain
    /// their ordinary memory behavior by default.
    [[nodiscard]] virtual std::uint8_t read8_with_idu(
        std::uint16_t address, std::uint16_t idu_address) {
        idu16(idu_address);
        return read8(address);
    }
    virtual void write8_with_idu(
        std::uint16_t address, std::uint8_t value, std::uint16_t idu_address) {
        idu16(idu_address);
        write8(address, value);
    }

    /// One four-T-cycle CPU access. Legacy buses retain access-before-tick.
    [[nodiscard]] virtual std::uint8_t read8_cycle(std::uint16_t address) {
        const auto value = read8(address);
        tick(4);
        return value;
    }
    virtual void write8_cycle(std::uint16_t address, std::uint8_t value) {
        write8(address, value);
        tick(4);
    }

    /// IDU-aware cycle variants allow hardware-aware buses to place both
    /// events at the same address-specific sample phase.
    [[nodiscard]] virtual std::uint8_t read8_cycle_with_idu(
        std::uint16_t address, std::uint16_t idu_address) {
        const auto value = read8_with_idu(address, idu_address);
        tick(4);
        return value;
    }
    virtual void write8_cycle_with_idu(
        std::uint16_t address, std::uint8_t value, std::uint16_t idu_address) {
        write8_with_idu(address, value, idu_address);
        tick(4);
    }
    /// Apply STOP's model-specific action. Returns true when STOP was consumed
    /// by a speed switch rather than entering the stopped state.
    [[nodiscard]] virtual bool handle_stop() { return false; }
    /// CPU time spent waiting during the most recent tick, e.g. for CGB DMA.
    [[nodiscard]] virtual std::uint32_t take_stall_cycles() { return 0; }
    virtual void set_cpu_halted(bool) {}
    /// Enabled interrupt lines sampled at the end of T2 in the preceding
    /// M-cycle, while the running CPU's IF/IE latch was still transparent.
    [[nodiscard]] virtual std::uint8_t fetch_irq_sample() const noexcept { return 0; }
};

struct CpuRegisters {
    std::uint8_t a{};
    std::uint8_t f{};
    std::uint8_t b{};
    std::uint8_t c{};
    std::uint8_t d{};
    std::uint8_t e{};
    std::uint8_t h{};
    std::uint8_t l{};
    std::uint16_t sp{};
    std::uint16_t pc{};

    [[nodiscard]] std::uint16_t af() const noexcept;
    [[nodiscard]] std::uint16_t bc() const noexcept;
    [[nodiscard]] std::uint16_t de() const noexcept;
    [[nodiscard]] std::uint16_t hl() const noexcept;

    void set_af(std::uint16_t value) noexcept;
    void set_bc(std::uint16_t value) noexcept;
    void set_de(std::uint16_t value) noexcept;
    void set_hl(std::uint16_t value) noexcept;
};

class Cpu {
public:
    static constexpr std::uint8_t kFlagZero = 0x80;
    static constexpr std::uint8_t kFlagSubtract = 0x40;
    static constexpr std::uint8_t kFlagHalfCarry = 0x20;
    static constexpr std::uint8_t kFlagCarry = 0x10;

    void reset_dmg() noexcept;
    void reset_cgb() noexcept;
    /// CGB hardware after the boot ROM selected DMG compatibility mode.
    void reset_cgb_compatibility(std::uint8_t initial_b = 0) noexcept;
    [[nodiscard]] std::uint32_t step(CpuBus& bus);

    [[nodiscard]] const CpuRegisters& registers() const noexcept;
    [[nodiscard]] CpuRegisters& registers() noexcept;
    [[nodiscard]] bool interrupt_master_enabled() const noexcept;
    [[nodiscard]] bool halted() const noexcept;
    [[nodiscard]] bool stopped() const noexcept;
    [[nodiscard]] bool locked() const noexcept;

private:
    CpuRegisters registers_{};
    bool ime_{};
    bool halted_{};
    bool stopped_{};
    bool locked_{};
    bool halt_bug_{};
    bool fetch_irq_overlap_{};
    std::uint8_t ime_enable_delay_{};
    std::uint32_t step_cycles_{};

    void cycle(CpuBus& bus);
    [[nodiscard]] std::uint8_t read_bus(CpuBus& bus, std::uint16_t address);
    [[nodiscard]] std::uint8_t read_bus_with_idu(
        CpuBus& bus, std::uint16_t address, std::uint16_t idu_address);
    void write_bus(CpuBus& bus, std::uint16_t address, std::uint8_t value);
    void write_bus_with_idu(
        CpuBus& bus, std::uint16_t address, std::uint8_t value,
        std::uint16_t idu_address);
    [[nodiscard]] std::uint8_t fetch_opcode(CpuBus& bus);
    [[nodiscard]] std::uint8_t fetch8(CpuBus& bus);
    [[nodiscard]] std::uint16_t fetch16(CpuBus& bus);
    [[nodiscard]] std::uint8_t read_r8(CpuBus& bus, unsigned index);
    void write_r8(CpuBus& bus, unsigned index, std::uint8_t value);
    [[nodiscard]] std::uint16_t read_r16(unsigned index) const noexcept;
    void write_r16(unsigned index, std::uint16_t value) noexcept;
    [[nodiscard]] std::uint16_t read_r16_stack(unsigned index) const noexcept;
    void write_r16_stack(unsigned index, std::uint16_t value) noexcept;
    [[nodiscard]] std::uint16_t read_r16_mem(unsigned index) const noexcept;
    [[nodiscard]] bool condition(unsigned index) const noexcept;
    void push(CpuBus& bus, std::uint16_t value);
    [[nodiscard]] std::uint16_t pop(CpuBus& bus);
    void execute_cb(CpuBus& bus, std::uint8_t opcode);
    void execute_alu(unsigned operation, std::uint8_t value) noexcept;
    void service_interrupt(CpuBus& bus, std::uint8_t pending, bool fetch_overlap);
    void finish_instruction() noexcept;
};

} // namespace steamgb
