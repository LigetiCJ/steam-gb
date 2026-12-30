// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace steamgb {

// This is local rule evaluation only; it does not guarantee achievement integrity.
enum class ValueWidth : std::uint8_t {
    Bits8 = 8,
    Bits16 = 16,
    Bits32 = 32,
};

enum class Endianness : std::uint8_t {
    Little,
    Big,
};

enum class Predicate : std::uint8_t {
    Equal,
    NotEqual,
    Less,
    LessOrEqual,
    Greater,
    GreaterOrEqual,
    // For MaskedEqual, compare (read & mask) to value.
    // MaskedSet/Clear test whether all masked bits are set/clear.
    MaskedEqual,
    MaskedSet,
    MaskedClear,
};

enum class Composition : std::uint8_t {
    And,
    Or,
};

struct Condition {
    // Address of the first byte. Multi-byte reads may not wrap past 0xFFFF.
    std::uint16_t address{};
    ValueWidth width{ValueWidth::Bits8};
    Endianness endianness{Endianness::Little};
    Predicate predicate{Predicate::Equal};
    std::uint32_t value{};
    std::uint32_t mask{};
};

struct Rule {
    // Stable local IDs: 1-64 ASCII letters, digits, '_', '-', or '.', starting
    // with a letter or digit. IDs must be unique within an Evaluator.
    std::string id;
    Composition composition{Composition::And};
    std::vector<Condition> conditions;
};

// Validates IDs, non-empty conditions, enum values, address spans, and values
// that do not fit the selected width. On failure, error describes the issue.
[[nodiscard]] bool validate_rule(const Rule& rule, std::string& error);
[[nodiscard]] bool is_valid_rule_id(std::string_view id) noexcept;

class Evaluator {
public:
    using ReadByte = std::function<std::uint8_t(std::uint16_t address)>;

    // Adds a validated rule. Duplicate IDs are rejected.
    [[nodiscard]] bool add_rule(Rule rule, std::string& error);

    // Samples all currently locked rules and returns IDs that became true on
    // this sample (a false-to-true transition). A rule unlocks only once.
    // The callback is the sole source of emulated bytes; an empty callback
    // throws std::invalid_argument.
    [[nodiscard]] std::vector<std::string> evaluate(const ReadByte& read_byte);

    [[nodiscard]] bool is_unlocked(std::string_view id) const noexcept;
    // Hydrate an already-unlocked rule without emitting a new unlock.
    void mark_unlocked(std::string_view id) noexcept;
    [[nodiscard]] std::size_t rule_count() const noexcept;

    // Retains rules while clearing edge history and one-shot unlock state.
    void reset() noexcept;

private:
    struct State {
        Rule rule;
        bool previous_match{};
        bool unlocked{};
    };

    std::vector<State> states_;
};

} // namespace steamgb
