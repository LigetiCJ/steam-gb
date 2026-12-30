// SPDX-License-Identifier: Apache-2.0

#include "steamgb/achievement_file.hpp"

#include <charconv>
#include <fstream>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace steamgb {
namespace {

constexpr std::size_t kMaxBytes = 64 * 1024;
constexpr std::size_t kMaxRules = 128;
constexpr std::size_t kMaxConditions = 16;

bool unsigned_number(std::string_view text, std::uint32_t& number) {
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) {
        text.remove_prefix(2);
        base = 16;
    }
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, number, base);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool read_test(std::istringstream& row, Condition& condition) {
    std::string address, width, endian, predicate, value, mask;
    if (!(row >> address >> width >> endian >> predicate)) return false;
    std::uint32_t number = 0;
    if (!unsigned_number(address, number) || number > 0xFFFF) return false;
    condition.address = static_cast<std::uint16_t>(number);
    if (width == "8") condition.width = ValueWidth::Bits8;
    else if (width == "16") condition.width = ValueWidth::Bits16;
    else if (width == "32") condition.width = ValueWidth::Bits32;
    else return false;
    if (endian == "le") condition.endianness = Endianness::Little;
    else if (endian == "be") condition.endianness = Endianness::Big;
    else return false;
    constexpr std::pair<std::string_view, Predicate> predicates[]{
        {"eq", Predicate::Equal}, {"ne", Predicate::NotEqual},
        {"lt", Predicate::Less}, {"le", Predicate::LessOrEqual},
        {"gt", Predicate::Greater}, {"ge", Predicate::GreaterOrEqual},
        {"masked-eq", Predicate::MaskedEqual},
        {"masked-set", Predicate::MaskedSet}, {"masked-clear", Predicate::MaskedClear}
    };
    for (const auto& [name, compare] : predicates) {
        if (predicate != name) continue;
        condition.predicate = compare;
        if (compare != Predicate::MaskedSet && compare != Predicate::MaskedClear &&
            (!(row >> value) || !unsigned_number(value, condition.value))) return false;
        if (compare == Predicate::MaskedEqual || compare == Predicate::MaskedSet ||
            compare == Predicate::MaskedClear) {
            if (!(row >> mask) || !unsigned_number(mask, condition.mask)) return false;
        }
        return true;
    }
    return false;
}

} // namespace

bool parse_achievement_profile(std::string_view text,
                               std::vector<SteamAchievementRule>& rules, std::string& error) {
    if (text.size() > kMaxBytes) {
        error = "Achievement profiles are limited to 64 KiB.";
        return false;
    }
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    std::istringstream input{std::string(text)};
    std::vector<SteamAchievementRule> parsed;
    std::unordered_set<std::string> ids;
    std::unordered_set<std::string> mapped_names;
    SteamAchievementRule current;
    bool version_seen = false;
    std::size_t line_number = 0;
    const auto fail = [&](std::string message) {
        error = "Achievement profile line " + std::to_string(line_number) + ": " + message;
        return false;
    };
    std::string line;
    while (std::getline(input, line)) {
        ++line_number;
        if (const auto comment = line.find('#'); comment != std::string::npos) line.resize(comment);
        std::istringstream row(line);
        std::string keyword;
        if (!(row >> keyword)) continue;
        if (!version_seen) {
            std::string version;
            if (keyword != "steamgb-achievements" || !(row >> version) || version != "1") {
                return fail("expected 'steamgb-achievements 1'.");
            }
            version_seen = true;
        } else if (keyword == "rule" && current.rule.id.empty()) {
            std::string composition;
            if (parsed.size() == kMaxRules || !(row >> current.rule.id >> current.api_name >> composition) ||
                (composition != "and" && composition != "or") ||
                !is_valid_rule_id(current.rule.id) || !ids.insert(current.rule.id).second) {
                return fail("invalid or duplicate rule; expected 'rule ID API_NAME and|or'.");
            }
            current.rule.composition = composition == "and" ? Composition::And : Composition::Or;
            if (current.api_name == "-") current.api_name.clear();
            else if (!is_valid_rule_id(current.api_name) || !mapped_names.insert(current.api_name).second) {
                return fail("invalid or duplicate Steam API name.");
            }
        } else if (keyword == "test" && !current.rule.id.empty()) {
            Condition condition;
            if (current.rule.conditions.size() == kMaxConditions || !read_test(row, condition)) {
                return fail("invalid test; expected 'test ADDRESS WIDTH le|be PREDICATE [VALUE] [MASK]'.");
            }
            current.rule.conditions.push_back(condition);
        } else if (keyword == "end" && !current.rule.id.empty()) {
            std::string validation_error;
            if (!validate_rule(current.rule, validation_error)) return fail(validation_error);
            parsed.push_back(std::move(current));
            current = {};
        } else {
            return fail("unexpected " + keyword + ".");
        }
        std::string extra;
        if (row >> extra) return fail("unexpected trailing data.");
    }
    if (!version_seen || !current.rule.id.empty() || parsed.empty()) {
        return fail("the file must contain at least one complete rule.");
    }
    rules = std::move(parsed);
    return true;
}

bool load_achievement_profile(const std::filesystem::path& path,
                              std::vector<SteamAchievementRule>& rules, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        error = "Achievement profile must be a regular file.";
        return false;
    }
    std::ifstream input(path, std::ios::binary);
    std::string bytes(kMaxBytes + 1, '\0');
    if (!input || (input.read(bytes.data(), static_cast<std::streamsize>(bytes.size())), input.bad())) {
        error = "Could not read the achievement profile.";
        return false;
    }
    bytes.resize(static_cast<std::size_t>(input.gcount()));
    return parse_achievement_profile(bytes, rules, error);
}

} // namespace steamgb
