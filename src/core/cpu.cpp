// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cpu.hpp"

#include <cstdint>

namespace steamgb {
namespace {

constexpr std::uint16_t kIe = 0xFFFF;
constexpr std::uint16_t kIf = 0xFF0F;
constexpr std::uint8_t kInterruptMask = 0x1F;

std::uint16_t pair(std::uint8_t high, std::uint8_t low) noexcept {
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(high) << 8U) | low
    );
}

} // namespace

std::uint16_t CpuRegisters::af() const noexcept { return pair(a, f); }
std::uint16_t CpuRegisters::bc() const noexcept { return pair(b, c); }
std::uint16_t CpuRegisters::de() const noexcept { return pair(d, e); }
std::uint16_t CpuRegisters::hl() const noexcept { return pair(h, l); }

void CpuRegisters::set_af(std::uint16_t value) noexcept {
    a = static_cast<std::uint8_t>(value >> 8U);
    f = static_cast<std::uint8_t>(value & 0xF0U);
}

void CpuRegisters::set_bc(std::uint16_t value) noexcept {
    b = static_cast<std::uint8_t>(value >> 8U);
    c = static_cast<std::uint8_t>(value);
}

void CpuRegisters::set_de(std::uint16_t value) noexcept {
    d = static_cast<std::uint8_t>(value >> 8U);
    e = static_cast<std::uint8_t>(value);
}

void CpuRegisters::set_hl(std::uint16_t value) noexcept {
    h = static_cast<std::uint8_t>(value >> 8U);
    l = static_cast<std::uint8_t>(value);
}

void Cpu::reset_dmg() noexcept {
    registers_ = {};
    registers_.a = 0x01;
    registers_.f = 0xB0;
    registers_.c = 0x13;
    registers_.e = 0xD8;
    registers_.h = 0x01;
    registers_.l = 0x4D;
    registers_.sp = 0xFFFE;
    registers_.pc = 0x0100;
    ime_ = false;
    halted_ = false;
    stopped_ = false;
    locked_ = false;
    halt_bug_ = false;
    fetch_irq_overlap_ = false;
    ime_enable_delay_ = 0;
    step_cycles_ = 0;
}

void Cpu::reset_cgb() noexcept {
    registers_ = {};
    registers_.a = 0x11;
    registers_.f = 0x80;
    registers_.d = 0xFF;
    registers_.e = 0x56;
    registers_.l = 0x0D;
    registers_.sp = 0xFFFE;
    registers_.pc = 0x0100;
    ime_ = false;
    halted_ = false;
    stopped_ = false;
    locked_ = false;
    halt_bug_ = false;
    fetch_irq_overlap_ = false;
    ime_enable_delay_ = 0;
    step_cycles_ = 0;
}

void Cpu::reset_cgb_compatibility(std::uint8_t initial_b) noexcept {
    // CGB boot ROM state for a monochrome cartridge. B is the documented
    // title-derived seed where applicable; the caller supplies that checksum.
    registers_ = {};
    registers_.a = 0x11;
    registers_.f = 0x80;
    registers_.b = initial_b;
    registers_.c = 0x00;
    registers_.d = 0x00;
    registers_.e = 0x08;
    registers_.set_hl(initial_b == 0x43U || initial_b == 0x58U
        ? 0x991AU : 0x007CU);
    registers_.sp = 0xFFFE;
    registers_.pc = 0x0100;
    ime_ = false;
    halted_ = false;
    stopped_ = false;
    locked_ = false;
    halt_bug_ = false;
    fetch_irq_overlap_ = false;
    ime_enable_delay_ = 0;
    step_cycles_ = 0;
}

std::uint32_t Cpu::step(CpuBus& bus) {
    step_cycles_ = 0;
    if (locked_ || stopped_) {
        cycle(bus);
        return step_cycles_;
    }

    const auto pending = static_cast<std::uint8_t>(
        bus.read8(kIe) & bus.read8(kIf) & kInterruptMask
    );
    const bool fetch_overlap =
        fetch_irq_overlap_ && pending != 0 &&
        (bus.fetch_irq_sample() & pending) != 0;
    fetch_irq_overlap_ = false;
    if (halted_) {
        if (pending == 0) {
            cycle(bus);
            return step_cycles_;
        }
        halted_ = false;
    }
    if (ime_ && pending != 0) {
        service_interrupt(bus, pending, fetch_overlap);
        return step_cycles_;
    }

    const auto opcode = fetch_opcode(bus);
    const unsigned x = opcode >> 6U;
    const unsigned y = (opcode >> 3U) & 7U;
    const unsigned z = opcode & 7U;
    const unsigned p = y >> 1U;
    const unsigned q = y & 1U;

    switch (x) {
    case 0:
        switch (z) {
        case 0:
            if (y == 0) { // NOP
                break;
            }
            if (y == 1) { // LD (a16), SP
                const auto address = fetch16(bus);
                write_bus(bus, address, static_cast<std::uint8_t>(registers_.sp));
                write_bus(bus, static_cast<std::uint16_t>(address + 1U),
                          static_cast<std::uint8_t>(registers_.sp >> 8U));
                break;
            }
            if (y == 2) { // STOP and its padding byte
                (void)fetch8(bus);
                stopped_ = !bus.handle_stop();
                break;
            }
            if (y == 3) {
                const auto offset = static_cast<std::int8_t>(fetch8(bus));
                cycle(bus);
                registers_.pc = static_cast<std::uint16_t>(registers_.pc + offset);
                break;
            }
            {
                const auto offset = static_cast<std::int8_t>(fetch8(bus));
                if (condition(y - 4U)) {
                    cycle(bus);
                    registers_.pc = static_cast<std::uint16_t>(registers_.pc + offset);
                }
            }
            break;
        case 1:
            if (q == 0) {
                write_r16(p, fetch16(bus));
            } else {
                const auto hl = registers_.hl();
                const auto value = read_r16(p);
                const auto sum = static_cast<std::uint32_t>(hl) + value;
                registers_.f = static_cast<std::uint8_t>(
                    (registers_.f & kFlagZero) |
                    (((hl & 0x0FFFU) + (value & 0x0FFFU) > 0x0FFFU)
                         ? kFlagHalfCarry : 0U) |
                    (sum > 0xFFFFU ? kFlagCarry : 0U));
                registers_.set_hl(static_cast<std::uint16_t>(sum));
                cycle(bus);
            }
            break;
        case 2: {
            const auto address = read_r16_mem(p);
            if (q == 0) {
                if (p == 2 || p == 3) {
                    write_bus_with_idu(bus, address, registers_.a, address);
                } else {
                    write_bus(bus, address, registers_.a);
                }
            } else {
                registers_.a = (p == 2 || p == 3)
                    ? read_bus_with_idu(bus, address, address)
                    : read_bus(bus, address);
            }
            if (p == 2) {
                registers_.set_hl(static_cast<std::uint16_t>(address + 1U));
            } else if (p == 3) {
                registers_.set_hl(static_cast<std::uint16_t>(address - 1U));
            }
            break;
        }
        case 3: {
            const auto value = read_r16(p);
            cycle(bus);
            bus.idu16(value);
            write_r16(p, static_cast<std::uint16_t>(value + (q == 0 ? 1 : -1)));
            break;
        }
        case 4: {
            const auto value = read_r8(bus, y);
            const auto result = static_cast<std::uint8_t>(value + 1U);
            registers_.f = static_cast<std::uint8_t>(
                (registers_.f & kFlagCarry) |
                (result == 0 ? kFlagZero : 0U) |
                ((value & 0x0FU) == 0x0FU ? kFlagHalfCarry : 0U));
            write_r8(bus, y, result);
            break;
        }
        case 5: {
            const auto value = read_r8(bus, y);
            const auto result = static_cast<std::uint8_t>(value - 1U);
            registers_.f = static_cast<std::uint8_t>(
                (registers_.f & kFlagCarry) | kFlagSubtract |
                (result == 0 ? kFlagZero : 0U) |
                ((value & 0x0FU) == 0 ? kFlagHalfCarry : 0U));
            write_r8(bus, y, result);
            break;
        }
        case 6: {
            const auto value = fetch8(bus);
            write_r8(bus, y, value);
            break;
        }
        case 7: {
            const auto value = registers_.a;
            const bool old_carry = (registers_.f & kFlagCarry) != 0;
            bool carry = false;
            switch (y) {
            case 0: // RLCA
                carry = (value & 0x80U) != 0;
                registers_.a = static_cast<std::uint8_t>((value << 1U) | (carry ? 1U : 0U));
                registers_.f = carry ? kFlagCarry : 0;
                break;
            case 1: // RRCA
                carry = (value & 1U) != 0;
                registers_.a = static_cast<std::uint8_t>((value >> 1U) | (carry ? 0x80U : 0U));
                registers_.f = carry ? kFlagCarry : 0;
                break;
            case 2: // RLA
                carry = (value & 0x80U) != 0;
                registers_.a = static_cast<std::uint8_t>((value << 1U) | (old_carry ? 1U : 0U));
                registers_.f = carry ? kFlagCarry : 0;
                break;
            case 3: // RRA
                carry = (value & 1U) != 0;
                registers_.a = static_cast<std::uint8_t>((value >> 1U) | (old_carry ? 0x80U : 0U));
                registers_.f = carry ? kFlagCarry : 0;
                break;
            case 4: { // DAA
                const bool subtract = (registers_.f & kFlagSubtract) != 0;
                bool new_carry = (registers_.f & kFlagCarry) != 0;
                std::uint8_t adjust = 0;
                if (!subtract) {
                    if (new_carry || registers_.a > 0x99U) {
                        adjust |= 0x60U;
                        new_carry = true;
                    }
                    if ((registers_.f & kFlagHalfCarry) != 0 ||
                        (registers_.a & 0x0FU) > 9U) {
                        adjust |= 0x06U;
                    }
                    registers_.a = static_cast<std::uint8_t>(registers_.a + adjust);
                } else {
                    if (new_carry) adjust |= 0x60U;
                    if ((registers_.f & kFlagHalfCarry) != 0) adjust |= 0x06U;
                    registers_.a = static_cast<std::uint8_t>(registers_.a - adjust);
                }
                registers_.f = static_cast<std::uint8_t>(
                    (subtract ? kFlagSubtract : 0U) |
                    (registers_.a == 0 ? kFlagZero : 0U) |
                    (new_carry ? kFlagCarry : 0U));
                break;
            }
            case 5: // CPL
                registers_.a = static_cast<std::uint8_t>(~registers_.a);
                registers_.f |= kFlagSubtract | kFlagHalfCarry;
                break;
            case 6: // SCF
                registers_.f = static_cast<std::uint8_t>(
                    (registers_.f & kFlagZero) | kFlagCarry);
                break;
            case 7: // CCF
                registers_.f = static_cast<std::uint8_t>(
                    (registers_.f & kFlagZero) |
                    ((registers_.f & kFlagCarry) == 0 ? kFlagCarry : 0U));
                break;
            }
            break;
        }
        break;
        }
        break;

    case 1:
        if (opcode == 0x76U) { // HALT
            const auto active = static_cast<std::uint8_t>(
                bus.read8(kIe) & bus.read8(kIf) & kInterruptMask);
            if (!ime_ && active != 0) {
                halt_bug_ = true;
            } else {
                halted_ = true;
            }
        } else {
            const auto value = read_r8(bus, z);
            write_r8(bus, y, value);
        }
        break;

    case 2:
        execute_alu(y, read_r8(bus, z));
        break;

    case 3:
        switch (z) {
        case 0:
            if (y <= 3U) { // RET cc
                cycle(bus);
                if (condition(y)) {
                    registers_.pc = pop(bus);
                    cycle(bus);
                }
            } else if (y == 4U) { // LDH (a8), A
                const auto offset = fetch8(bus);
                write_bus(bus, static_cast<std::uint16_t>(0xFF00U | offset), registers_.a);
            } else if (y == 5U) { // ADD SP, e8
                const auto offset = static_cast<std::int8_t>(fetch8(bus));
                const auto unsigned_offset = static_cast<std::uint8_t>(offset);
                const auto sp = registers_.sp;
                registers_.f = static_cast<std::uint8_t>(
                    (((sp & 0x0FU) + (unsigned_offset & 0x0FU) > 0x0FU)
                         ? kFlagHalfCarry : 0U) |
                    (((sp & 0xFFU) + unsigned_offset > 0xFFU) ? kFlagCarry : 0U));
                cycle(bus);
                cycle(bus);
                registers_.sp = static_cast<std::uint16_t>(sp + offset);
            } else if (y == 6U) { // LDH A, (a8)
                const auto offset = fetch8(bus);
                registers_.a = read_bus(bus, static_cast<std::uint16_t>(0xFF00U | offset));
            } else { // LD HL, SP+e8
                const auto offset = static_cast<std::int8_t>(fetch8(bus));
                const auto unsigned_offset = static_cast<std::uint8_t>(offset);
                const auto sp = registers_.sp;
                registers_.f = static_cast<std::uint8_t>(
                    (((sp & 0x0FU) + (unsigned_offset & 0x0FU) > 0x0FU)
                         ? kFlagHalfCarry : 0U) |
                    (((sp & 0xFFU) + unsigned_offset > 0xFFU) ? kFlagCarry : 0U));
                registers_.set_hl(static_cast<std::uint16_t>(sp + offset));
                cycle(bus);
            }
            break;
        case 1:
            if (q == 0) { // POP
                write_r16_stack(p, pop(bus));
            } else if (p == 0) { // RET
                registers_.pc = pop(bus);
                cycle(bus);
            } else if (p == 1) { // RETI
                registers_.pc = pop(bus);
                ime_ = true;
                ime_enable_delay_ = 0;
                cycle(bus);
            } else if (p == 2) { // JP HL
                registers_.pc = registers_.hl();
            } else { // LD SP, HL
                registers_.sp = registers_.hl();
                cycle(bus);
            }
            break;
        case 2:
            if (y <= 3U) { // JP cc, a16
                const auto address = fetch16(bus);
                if (condition(y)) {
                    cycle(bus);
                    registers_.pc = address;
                }
            } else if (y == 4U) { // LD (C), A
                write_bus(bus, static_cast<std::uint16_t>(0xFF00U | registers_.c), registers_.a);
            } else if (y == 5U) { // LD (a16), A
                const auto address = fetch16(bus);
                write_bus(bus, address, registers_.a);
            } else if (y == 6U) { // LD A, (C)
                registers_.a = read_bus(bus, static_cast<std::uint16_t>(0xFF00U | registers_.c));
            } else { // LD A, (a16)
                const auto address = fetch16(bus);
                registers_.a = read_bus(bus, address);
            }
            break;
        case 3:
            if (y == 0U) { // JP a16
                registers_.pc = fetch16(bus);
                cycle(bus);
            } else if (y == 1U) { // PREFIX CB
                execute_cb(bus, fetch8(bus));
            } else if (y == 6U) { // DI
                ime_ = false;
                ime_enable_delay_ = 0;
            } else if (y == 7U) { // EI
                if (!ime_ && ime_enable_delay_ == 0) {
                    ime_enable_delay_ = 2;
                }
            } else {
                locked_ = true; // Unassigned opcodes lock the CPU.
            }
            break;
        case 4:
            if (y <= 3U) { // CALL cc, a16
                const auto address = fetch16(bus);
                if (condition(y)) {
                    push(bus, registers_.pc);
                    registers_.pc = address;
                }
            } else {
                locked_ = true;
            }
            break;
        case 5:
            if (q == 0) { // PUSH
                push(bus, read_r16_stack(p));
            } else if (p == 0) { // CALL a16
                const auto address = fetch16(bus);
                push(bus, registers_.pc);
                registers_.pc = address;
            } else {
                locked_ = true;
            }
            break;
        case 6:
            execute_alu(y, fetch8(bus));
            break;
        case 7: // RST
            push(bus, registers_.pc);
            registers_.pc = static_cast<std::uint16_t>(y * 8U);
            break;
        }
        break;
    }

    registers_.f &= 0xF0U;
    // A running single-M-cycle instruction can overlap the fetch that
    // triggers dispatch. HALT releases through its own capture path. Leave
    // multi-cycle instructions on the existing path until their terminal
    // bus phases are modeled.
    // https://ajoneil.github.io/dmg-timing-spec/interrupt-dispatch.html
    fetch_irq_overlap_ = ime_ && !halted_ && step_cycles_ == 4;
    finish_instruction();
    return step_cycles_;
}

const CpuRegisters& Cpu::registers() const noexcept { return registers_; }
CpuRegisters& Cpu::registers() noexcept { return registers_; }
bool Cpu::interrupt_master_enabled() const noexcept { return ime_; }
bool Cpu::halted() const noexcept { return halted_; }
bool Cpu::stopped() const noexcept { return stopped_; }
bool Cpu::locked() const noexcept { return locked_; }

void Cpu::cycle(CpuBus& bus) {
    bus.set_cpu_halted(halted_);
    bus.tick(4);
    step_cycles_ += 4U + bus.take_stall_cycles();
}

std::uint8_t Cpu::read_bus(CpuBus& bus, std::uint16_t address) {
    const auto value = bus.read8_cycle(address);
    step_cycles_ += 4U + bus.take_stall_cycles();
    return value;
}

std::uint8_t Cpu::read_bus_with_idu(
    CpuBus& bus, std::uint16_t address, std::uint16_t idu_address) {
    const auto value = bus.read8_cycle_with_idu(address, idu_address);
    step_cycles_ += 4U + bus.take_stall_cycles();
    return value;
}

void Cpu::write_bus(CpuBus& bus, std::uint16_t address, std::uint8_t value) {
    bus.write8_cycle(address, value);
    step_cycles_ += 4U + bus.take_stall_cycles();
}

void Cpu::write_bus_with_idu(
    CpuBus& bus, std::uint16_t address, std::uint8_t value,
    std::uint16_t idu_address) {
    bus.write8_cycle_with_idu(address, value, idu_address);
    step_cycles_ += 4U + bus.take_stall_cycles();
}

std::uint8_t Cpu::fetch_opcode(CpuBus& bus) {
    const auto value = halt_bug_
        ? read_bus(bus, registers_.pc)
        : read_bus_with_idu(bus, registers_.pc, registers_.pc);
    if (halt_bug_) {
        halt_bug_ = false;
    } else {
        ++registers_.pc;
    }
    return value;
}

std::uint8_t Cpu::fetch8(CpuBus& bus) {
    const auto value = read_bus_with_idu(bus, registers_.pc, registers_.pc);
    ++registers_.pc;
    return value;
}

std::uint16_t Cpu::fetch16(CpuBus& bus) {
    const auto low = fetch8(bus);
    return pair(fetch8(bus), low);
}

std::uint8_t Cpu::read_r8(CpuBus& bus, unsigned index) {
    switch (index & 7U) {
    case 0: return registers_.b;
    case 1: return registers_.c;
    case 2: return registers_.d;
    case 3: return registers_.e;
    case 4: return registers_.h;
    case 5: return registers_.l;
    case 6: return read_bus(bus, registers_.hl());
    default: return registers_.a;
    }
}

void Cpu::write_r8(CpuBus& bus, unsigned index, std::uint8_t value) {
    switch (index & 7U) {
    case 0: registers_.b = value; break;
    case 1: registers_.c = value; break;
    case 2: registers_.d = value; break;
    case 3: registers_.e = value; break;
    case 4: registers_.h = value; break;
    case 5: registers_.l = value; break;
    case 6: write_bus(bus, registers_.hl(), value); break;
    default: registers_.a = value; break;
    }
}

std::uint16_t Cpu::read_r16(unsigned index) const noexcept {
    switch (index & 3U) {
    case 0: return registers_.bc();
    case 1: return registers_.de();
    case 2: return registers_.hl();
    default: return registers_.sp;
    }
}

void Cpu::write_r16(unsigned index, std::uint16_t value) noexcept {
    switch (index & 3U) {
    case 0: registers_.set_bc(value); break;
    case 1: registers_.set_de(value); break;
    case 2: registers_.set_hl(value); break;
    default: registers_.sp = value; break;
    }
}

std::uint16_t Cpu::read_r16_stack(unsigned index) const noexcept {
    return (index & 3U) == 3U ? registers_.af() : read_r16(index);
}

void Cpu::write_r16_stack(unsigned index, std::uint16_t value) noexcept {
    if ((index & 3U) == 3U) {
        registers_.set_af(value);
    } else {
        write_r16(index, value);
    }
}

std::uint16_t Cpu::read_r16_mem(unsigned index) const noexcept {
    switch (index & 3U) {
    case 0: return registers_.bc();
    case 1: return registers_.de();
    default: return registers_.hl();
    }
}

bool Cpu::condition(unsigned index) const noexcept {
    switch (index & 3U) {
    case 0: return (registers_.f & kFlagZero) == 0;
    case 1: return (registers_.f & kFlagZero) != 0;
    case 2: return (registers_.f & kFlagCarry) == 0;
    default: return (registers_.f & kFlagCarry) != 0;
    }
}

void Cpu::push(CpuBus& bus, std::uint16_t value) {
    const auto first_decrement = registers_.sp;
    --registers_.sp;
    cycle(bus);
    bus.idu16(first_decrement);
    write_bus(bus, registers_.sp, static_cast<std::uint8_t>(value >> 8U));
    const auto second_decrement = registers_.sp;
    --registers_.sp;
    write_bus_with_idu(
        bus, registers_.sp, static_cast<std::uint8_t>(value),
        second_decrement);
}

std::uint16_t Cpu::pop(CpuBus& bus) {
    const auto low = read_bus_with_idu(bus, registers_.sp, registers_.sp);
    ++registers_.sp;
    const auto high = read_bus(bus, registers_.sp);
    ++registers_.sp;
    return pair(high, low);
}

void Cpu::execute_cb(CpuBus& bus, std::uint8_t opcode) {
    const unsigned x = opcode >> 6U;
    const unsigned y = (opcode >> 3U) & 7U;
    const unsigned z = opcode & 7U;
    const auto value = read_r8(bus, z);

    if (x == 1U) { // BIT
        registers_.f = static_cast<std::uint8_t>(
            (registers_.f & kFlagCarry) | kFlagHalfCarry |
            ((value & (1U << y)) == 0 ? kFlagZero : 0U));
        return;
    }
    if (x == 2U) { // RES
        write_r8(bus, z, static_cast<std::uint8_t>(value & ~(1U << y)));
        return;
    }
    if (x == 3U) { // SET
        write_r8(bus, z, static_cast<std::uint8_t>(value | (1U << y)));
        return;
    }

    std::uint8_t result = value;
    bool carry = false;
    switch (y) {
    case 0: // RLC
        carry = (value & 0x80U) != 0;
        result = static_cast<std::uint8_t>((value << 1U) | (carry ? 1U : 0U));
        break;
    case 1: // RRC
        carry = (value & 1U) != 0;
        result = static_cast<std::uint8_t>((value >> 1U) | (carry ? 0x80U : 0U));
        break;
    case 2: // RL
        carry = (value & 0x80U) != 0;
        result = static_cast<std::uint8_t>(
            (value << 1U) | ((registers_.f & kFlagCarry) != 0 ? 1U : 0U));
        break;
    case 3: // RR
        carry = (value & 1U) != 0;
        result = static_cast<std::uint8_t>(
            (value >> 1U) | ((registers_.f & kFlagCarry) != 0 ? 0x80U : 0U));
        break;
    case 4: // SLA
        carry = (value & 0x80U) != 0;
        result = static_cast<std::uint8_t>(value << 1U);
        break;
    case 5: // SRA
        carry = (value & 1U) != 0;
        result = static_cast<std::uint8_t>((value >> 1U) | (value & 0x80U));
        break;
    case 6: // SWAP
        result = static_cast<std::uint8_t>((value << 4U) | (value >> 4U));
        break;
    case 7: // SRL
        carry = (value & 1U) != 0;
        result = static_cast<std::uint8_t>(value >> 1U);
        break;
    }
    registers_.f = static_cast<std::uint8_t>(
        (result == 0 ? kFlagZero : 0U) | (carry ? kFlagCarry : 0U));
    write_r8(bus, z, result);
}

void Cpu::execute_alu(unsigned operation, std::uint8_t value) noexcept {
    const auto a = registers_.a;
    const unsigned carry_in =
        (operation == 1U || operation == 3U) && (registers_.f & kFlagCarry) != 0
            ? 1U : 0U;

    switch (operation & 7U) {
    case 0: // ADD
    case 1: { // ADC
        const auto sum = static_cast<unsigned>(a) + value + carry_in;
        const auto result = static_cast<std::uint8_t>(sum);
        registers_.a = result;
        registers_.f = static_cast<std::uint8_t>(
            (result == 0 ? kFlagZero : 0U) |
            (((a & 0x0FU) + (value & 0x0FU) + carry_in > 0x0FU)
                 ? kFlagHalfCarry : 0U) |
            (sum > 0xFFU ? kFlagCarry : 0U));
        break;
    }
    case 2: // SUB
    case 3: { // SBC
        const unsigned subtrahend = static_cast<unsigned>(value) + carry_in;
        const auto result = static_cast<std::uint8_t>(a - subtrahend);
        registers_.a = result;
        registers_.f = static_cast<std::uint8_t>(
            kFlagSubtract | (result == 0 ? kFlagZero : 0U) |
            ((a & 0x0FU) < ((value & 0x0FU) + carry_in) ? kFlagHalfCarry : 0U) |
            (static_cast<unsigned>(a) < subtrahend ? kFlagCarry : 0U));
        break;
    }
    case 4: // AND
        registers_.a = static_cast<std::uint8_t>(a & value);
        registers_.f = static_cast<std::uint8_t>(
            (registers_.a == 0 ? kFlagZero : 0U) | kFlagHalfCarry);
        break;
    case 5: // XOR
        registers_.a = static_cast<std::uint8_t>(a ^ value);
        registers_.f = registers_.a == 0 ? kFlagZero : 0U;
        break;
    case 6: // OR
        registers_.a = static_cast<std::uint8_t>(a | value);
        registers_.f = registers_.a == 0 ? kFlagZero : 0U;
        break;
    case 7: { // CP
        const auto result = static_cast<std::uint8_t>(a - value);
        registers_.f = static_cast<std::uint8_t>(
            kFlagSubtract | (result == 0 ? kFlagZero : 0U) |
            ((a & 0x0FU) < (value & 0x0FU) ? kFlagHalfCarry : 0U) |
            (a < value ? kFlagCarry : 0U));
        break;
    }
    }
}

void Cpu::service_interrupt(CpuBus& bus, std::uint8_t pending, bool fetch_overlap) {
    // EI takes effect after the following instruction. If that instruction is
    // HALT with an interrupt already pending, HALT sets the halt bug while the
    // delayed EI enables IME at instruction completion. The interrupt then
    // returns to the HALT opcode, rather than the byte after it.
    if (halt_bug_) {
        --registers_.pc;
        halt_bug_ = false;
    }

    ime_ = false;
    ime_enable_delay_ = 0;
    halted_ = false;
    cycle(bus);
    const auto first_decrement = registers_.sp;
    --registers_.sp;
    cycle(bus);
    bus.idu16(first_decrement);

    // The high byte is pushed first. If it lands on IE, dispatch selection
    // observes the changed enable bits; an empty enabled-request set cancels
    // the dispatch without acknowledging IF. The low-byte write happens after
    // this decision, so an IE change there cannot cancel the selected request.
    write_bus(bus, registers_.sp,
              static_cast<std::uint8_t>(registers_.pc >> 8U));
    pending = static_cast<std::uint8_t>(
        bus.read8(kIe) & bus.read8(kIf) & kInterruptMask
    );
    if (pending == 0) {
        const auto second_decrement = registers_.sp;
        --registers_.sp;
        write_bus_with_idu(
            bus, registers_.sp, static_cast<std::uint8_t>(registers_.pc),
            second_decrement);
        if (!fetch_overlap) {
            cycle(bus);
        }
        registers_.pc = 0;
        return;
    }

    unsigned index = 0;
    while ((pending & (1U << index)) == 0) {
        ++index;
    }
    bus.write8(kIf, static_cast<std::uint8_t>(
        bus.read8(kIf) & ~(1U << index)));

    const auto second_decrement = registers_.sp;
    --registers_.sp;
    write_bus_with_idu(
        bus, registers_.sp, static_cast<std::uint8_t>(registers_.pc),
        second_decrement);
    // With an overlapped trigger, the next instruction's ordinary opcode
    // read accounts for the vector-fetch M-cycle.
    if (!fetch_overlap) {
        cycle(bus);
    }
    registers_.pc = static_cast<std::uint16_t>(0x0040U + index * 8U);
}

void Cpu::finish_instruction() noexcept {
    if (ime_enable_delay_ != 0 && --ime_enable_delay_ == 0) {
        ime_ = true;
    }
}

} // namespace steamgb
