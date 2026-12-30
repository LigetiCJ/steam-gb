// SPDX-License-Identifier: Apache-2.0

#include "steamgb/achievement_profile.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

steamgb::Condition condition(
    std::uint16_t address,
    steamgb::ValueWidth width,
    steamgb::Predicate predicate,
    std::uint32_t value,
    steamgb::Endianness endianness = steamgb::Endianness::Little,
    std::uint32_t mask = 0
) {
    return {address, width, endianness, predicate, value, mask};
}

void test_injected_reader_and_arbitrary_addresses() {
    steamgb::Evaluator evaluator;
    std::string error;
    steamgb::Rule rule{"arbitrary-address", steamgb::Composition::And, {
        condition(0x1234, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0xA5),
        condition(0xFFFF, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0x7E),
    }};
    check(evaluator.add_rule(std::move(rule), error), "accepts arbitrary addresses including 0xFFFF");

    std::array<std::uint8_t, 2> supplied{0xA5, 0x7E};
    std::vector<std::uint16_t> addresses;
    const auto unlocked = evaluator.evaluate([&](std::uint16_t address) {
        addresses.push_back(address);
        if (address == 0x1234) {
            return supplied[0];
        }
        if (address == 0xFFFF) {
            return supplied[1];
        }
        return std::uint8_t{0};
    });
    check(unlocked.size() == 1 && unlocked.front() == "arbitrary-address",
          "reads exclusively via injected callback and unlocks on matching values");
    check(addresses.size() == 2 && addresses[0] == 0x1234 && addresses[1] == 0xFFFF,
          "requests exact configured addresses from callback");
}

void test_width_endianness_and_comparisons() {
    steamgb::Evaluator evaluator;
    std::string error;
    const std::vector<steamgb::Rule> rules{
        {"little16", steamgb::Composition::And, {
            condition(0x2100, steamgb::ValueWidth::Bits16, steamgb::Predicate::Equal,
                      0x1234, steamgb::Endianness::Little),
        }},
        {"big16", steamgb::Composition::And, {
            condition(0x2200, steamgb::ValueWidth::Bits16, steamgb::Predicate::Greater,
                      0x1233, steamgb::Endianness::Big),
        }},
        {"wide32", steamgb::Composition::And, {
            condition(0x2300, steamgb::ValueWidth::Bits32, steamgb::Predicate::GreaterOrEqual,
                      0x89ABCDEF, steamgb::Endianness::Big),
        }},
        {"not-equal", steamgb::Composition::And, {
            condition(0x2400, steamgb::ValueWidth::Bits8, steamgb::Predicate::NotEqual, 3),
        }},
        {"less-equal", steamgb::Composition::And, {
            condition(0x2401, steamgb::ValueWidth::Bits8, steamgb::Predicate::LessOrEqual, 8),
        }},
        {"less", steamgb::Composition::And, {
            condition(0x2402, steamgb::ValueWidth::Bits8, steamgb::Predicate::Less, 9),
        }},
        {"greater-equal", steamgb::Composition::And, {
            condition(0x2403, steamgb::ValueWidth::Bits8, steamgb::Predicate::GreaterOrEqual, 8),
        }},
    };
    for (auto rule : rules) {
        check(evaluator.add_rule(std::move(rule), error), "accepts valid comparison rule");
    }

    const auto unlocked = evaluator.evaluate([](std::uint16_t address) -> std::uint8_t {
        switch (address) {
        case 0x2100: return 0x34;
        case 0x2101: return 0x12;
        case 0x2200: return 0x12;
        case 0x2201: return 0x34;
        case 0x2300: return 0x89;
        case 0x2301: return 0xAB;
        case 0x2302: return 0xCD;
        case 0x2303: return 0xEF;
        case 0x2400: return 4;
        case 0x2401: return 8;
        case 0x2402: return 8;
        case 0x2403: return 8;
        default: return 0;
        }
    });
    check(unlocked.size() == rules.size(), "supports 8/16/32-bit reads and all ordering/equality comparisons");
}

void test_masked_predicates_and_composition() {
    steamgb::Evaluator evaluator;
    std::string error;
    check(evaluator.add_rule({"all-bits", steamgb::Composition::And, {
        condition(0x10, steamgb::ValueWidth::Bits8, steamgb::Predicate::MaskedSet, 0, steamgb::Endianness::Little, 0x05),
        condition(0x11, steamgb::ValueWidth::Bits8, steamgb::Predicate::MaskedClear, 0, steamgb::Endianness::Little, 0x0C),
    }}, error), "accepts masked set/clear predicates in AND rule");
    check(evaluator.add_rule({"any-condition", steamgb::Composition::Or, {
        condition(0x12, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0xFF),
        condition(0x13, steamgb::ValueWidth::Bits8, steamgb::Predicate::MaskedEqual, 0xA0, steamgb::Endianness::Little, 0xF0),
    }}, error), "accepts OR and masked equality");

    const auto unlocked = evaluator.evaluate([](std::uint16_t address) -> std::uint8_t {
        switch (address) {
        case 0x10: return 0x05;
        case 0x11: return 0x03;
        case 0x12: return 0;
        case 0x13: return 0xA7;
        default: return 0;
        }
    });
    check(unlocked.size() == 2, "AND requires all predicates and OR requires any predicate");
}

void test_edge_trigger_and_one_shot_dedupe() {
    steamgb::Evaluator evaluator;
    std::string error;
    check(evaluator.add_rule({"edge", steamgb::Composition::And, {
        condition(0x80, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 1),
    }}, error), "adds edge rule");

    std::uint8_t value = 0;
    auto reader = [&](std::uint16_t) { return value; };
    check(evaluator.evaluate(reader).empty(), "false initial sample does not unlock");
    value = 1;
    check(evaluator.evaluate(reader) == std::vector<std::string>{"edge"},
          "false-to-true transition unlocks");
    check(evaluator.evaluate(reader).empty(), "continuously true rule does not unlock twice");
    value = 0;
    check(evaluator.evaluate(reader).empty(), "falling edge does not unlock");
    value = 1;
    check(evaluator.evaluate(reader).empty(), "one-shot rule remains deduplicated after another rising edge");
    check(evaluator.is_unlocked("edge"), "unlock state is queryable");
    evaluator.reset();
    check(!evaluator.is_unlocked("edge"), "reset clears unlock state");
    check(evaluator.evaluate(reader) == std::vector<std::string>{"edge"},
          "reset also clears edge history and permits a new unlock");
}

void test_invalid_rules_and_api_names() {
    std::string error;
    check(!steamgb::is_valid_rule_id(""), "empty API name is invalid");
    check(!steamgb::is_valid_rule_id("_starts-wrong"), "API name must start with letter or digit");
    check(!steamgb::is_valid_rule_id("bad name"), "spaces are rejected in API names");
    check(steamgb::is_valid_rule_id("boss_1.clear"), "documented API name characters are accepted");

    steamgb::Evaluator evaluator;
    check(!evaluator.add_rule({"empty", steamgb::Composition::And, {}}, error) && !error.empty(),
          "rejects empty conditions");
    check(!evaluator.add_rule({"wrap", steamgb::Composition::And, {
        condition(0xFFFF, steamgb::ValueWidth::Bits16, steamgb::Predicate::Equal, 1),
    }}, error), "rejects multi-byte spans crossing 0xFFFF");
    check(!evaluator.add_rule({"too-wide", steamgb::Composition::And, {
        condition(0, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0x100),
    }}, error), "rejects comparison values exceeding width");
    check(!evaluator.add_rule({"bad-mask", steamgb::Composition::And, {
        condition(0, steamgb::ValueWidth::Bits8, steamgb::Predicate::MaskedEqual, 0x02,
                  steamgb::Endianness::Little, 0x01),
    }}, error), "rejects masked equality values outside mask");
    check(!evaluator.add_rule({"bad-endian", steamgb::Composition::And, {
        condition(0, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0,
                  static_cast<steamgb::Endianness>(99)),
    }}, error), "rejects invalid enum values");
    check(evaluator.add_rule({"duplicate", steamgb::Composition::And, {
        condition(0, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0),
    }}, error), "accepts first unique API name");
    check(!evaluator.add_rule({"duplicate", steamgb::Composition::And, {
        condition(1, steamgb::ValueWidth::Bits8, steamgb::Predicate::Equal, 0),
    }}, error), "rejects duplicate API names");

    bool threw = false;
    try {
        (void)evaluator.evaluate({});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "rejects missing reader callback at evaluation time");
}

} // namespace

int main() {
    test_injected_reader_and_arbitrary_addresses();
    test_width_endianness_and_comparisons();
    test_masked_predicates_and_composition();
    test_edge_trigger_and_one_shot_dedupe();
    test_invalid_rules_and_api_names();
    if (failures != 0) {
        std::cerr << failures << " achievement profile test(s) failed\n";
        return 1;
    }
    std::cout << "All achievement profile tests passed\n";
    return 0;
}
