// SPDX-License-Identifier: Apache-2.0

#include "steamgb/achievement_profile.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace steamgb {
namespace {

[[nodiscard]] bool valid_width(ValueWidth width) noexcept {
    return width == ValueWidth::Bits8 || width == ValueWidth::Bits16 ||
           width == ValueWidth::Bits32;
}

[[nodiscard]] bool valid_endianness(Endianness endianness) noexcept {
    return endianness == Endianness::Little || endianness == Endianness::Big;
}

[[nodiscard]] bool valid_predicate(Predicate predicate) noexcept {
    switch (predicate) {
    case Predicate::Equal:
    case Predicate::NotEqual:
    case Predicate::Less:
    case Predicate::LessOrEqual:
    case Predicate::Greater:
    case Predicate::GreaterOrEqual:
    case Predicate::MaskedEqual:
    case Predicate::MaskedSet:
    case Predicate::MaskedClear:
        return true;
    }
    return false;
}

[[nodiscard]] std::uint64_t width_max(ValueWidth width) noexcept {
    if (width == ValueWidth::Bits32) {
        return std::numeric_limits<std::uint32_t>::max();
    }
    return (std::uint64_t{1} << static_cast<unsigned>(width)) - 1U;
}

[[nodiscard]] std::uint32_t read_value(
    const Condition& condition,
    const Evaluator::ReadByte& read_byte
) {
    const auto byte_count = static_cast<unsigned>(condition.width) / 8U;
    std::uint32_t result = 0;
    for (unsigned index = 0; index < byte_count; ++index) {
        const auto address = static_cast<std::uint16_t>(
            static_cast<std::uint32_t>(condition.address) + index
        );
        const auto byte = static_cast<std::uint32_t>(read_byte(address));
        const auto shift = condition.endianness == Endianness::Little
            ? index * 8U
            : (byte_count - index - 1U) * 8U;
        result |= byte << shift;
    }
    return result;
}

[[nodiscard]] bool matches(const Condition& condition, std::uint32_t observed) noexcept {
    switch (condition.predicate) {
    case Predicate::Equal:
        return observed == condition.value;
    case Predicate::NotEqual:
        return observed != condition.value;
    case Predicate::Less:
        return observed < condition.value;
    case Predicate::LessOrEqual:
        return observed <= condition.value;
    case Predicate::Greater:
        return observed > condition.value;
    case Predicate::GreaterOrEqual:
        return observed >= condition.value;
    case Predicate::MaskedEqual:
        return (observed & condition.mask) == condition.value;
    case Predicate::MaskedSet:
        return (observed & condition.mask) == condition.mask;
    case Predicate::MaskedClear:
        return (observed & condition.mask) == 0;
    }
    return false;
}

[[nodiscard]] bool matches(const Rule& rule, const Evaluator::ReadByte& read_byte) {
    if (rule.composition == Composition::And) {
        for (const auto& condition : rule.conditions) {
            if (!matches(condition, read_value(condition, read_byte))) {
                return false;
            }
        }
        return true;
    }

    for (const auto& condition : rule.conditions) {
        if (matches(condition, read_value(condition, read_byte))) {
            return true;
        }
    }
    return false;
}

} // namespace

bool is_valid_rule_id(std::string_view id) noexcept {
    if (id.empty() || id.size() > 64U) {
        return false;
    }
    const auto is_alphanumeric = [](char character) {
        return (character >= 'a' && character <= 'z') ||
               (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9');
    };
    if (!is_alphanumeric(id.front())) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [&](char character) {
        return is_alphanumeric(character) || character == '_' ||
               character == '-' || character == '.';
    });
}

bool validate_rule(const Rule& rule, std::string& error) {
    error.clear();
    if (!is_valid_rule_id(rule.id)) {
        error = "rule ID must be 1-64 ASCII letters, digits, '.', '_' or '-', and start with a letter or digit";
        return false;
    }
    if (rule.composition != Composition::And && rule.composition != Composition::Or) {
        error = "rule composition is invalid";
        return false;
    }
    if (rule.conditions.empty()) {
        error = "rule must contain at least one condition";
        return false;
    }

    for (const auto& condition : rule.conditions) {
        if (!valid_width(condition.width)) {
            error = "condition width must be 8, 16, or 32 bits";
            return false;
        }
        if (!valid_endianness(condition.endianness)) {
            error = "condition endianness is invalid";
            return false;
        }
        if (!valid_predicate(condition.predicate)) {
            error = "condition predicate is invalid";
            return false;
        }

        const auto byte_count = static_cast<unsigned>(condition.width) / 8U;
        if (static_cast<std::uint32_t>(condition.address) + byte_count > 0x10000U) {
            error = "condition byte span exceeds the 16-bit address space";
            return false;
        }

        const auto max_value = width_max(condition.width);
        if (condition.predicate == Predicate::MaskedEqual ||
            condition.predicate == Predicate::MaskedSet ||
            condition.predicate == Predicate::MaskedClear) {
            if (condition.mask == 0 || condition.mask > max_value) {
                error = "masked predicate requires a non-zero mask that fits the selected width";
                return false;
            }
            if (condition.predicate == Predicate::MaskedEqual &&
                (condition.value > max_value || (condition.value & ~condition.mask) != 0)) {
                error = "masked-equality value must fit the width and contain only masked bits";
                return false;
            }
            if (condition.predicate != Predicate::MaskedEqual && condition.value != 0) {
                error = "masked-set and masked-clear predicates do not take a comparison value";
                return false;
            }
        } else if (condition.value > max_value) {
            error = "comparison value does not fit the selected width";
            return false;
        } else if (condition.mask != 0) {
            error = "comparison predicates do not take a mask";
            return false;
        }
    }
    return true;
}

bool Evaluator::add_rule(Rule rule, std::string& error) {
    if (!validate_rule(rule, error)) {
        return false;
    }
    const auto duplicate = std::find_if(states_.begin(), states_.end(), [&](const State& state) {
        return state.rule.id == rule.id;
    });
    if (duplicate != states_.end()) {
        error = "rule ID is already registered";
        return false;
    }
    states_.push_back(State{std::move(rule), false, false});
    return true;
}

std::vector<std::string> Evaluator::evaluate(const ReadByte& read_byte) {
    if (!read_byte) {
        throw std::invalid_argument("achievement evaluator requires a byte-reader callback");
    }

    std::vector<std::string> newly_unlocked;
    for (auto& state : states_) {
        if (state.unlocked) {
            continue;
        }
        const bool currently_matches = matches(state.rule, read_byte);
        if (currently_matches && !state.previous_match) {
            state.unlocked = true;
            newly_unlocked.push_back(state.rule.id);
        }
        state.previous_match = currently_matches;
    }
    return newly_unlocked;
}

bool Evaluator::is_unlocked(std::string_view id) const noexcept {
    const auto found = std::find_if(states_.begin(), states_.end(), [&](const State& state) {
        return state.rule.id == id;
    });
    return found != states_.end() && found->unlocked;
}

std::size_t Evaluator::rule_count() const noexcept {
    return states_.size();
}

void Evaluator::mark_unlocked(std::string_view id) noexcept {
    const auto found = std::find_if(states_.begin(), states_.end(), [&](const State& state) {
        return state.rule.id == id;
    });
    if (found != states_.end()) found->unlocked = true;
}

void Evaluator::reset() noexcept {
    for (auto& state : states_) {
        state.previous_match = false;
        state.unlocked = false;
    }
}

} // namespace steamgb
