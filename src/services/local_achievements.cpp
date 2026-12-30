// SPDX-License-Identifier: Apache-2.0

#include "steamgb/local_achievements.hpp"

#include <stdexcept>
#include <utility>

namespace steamgb {
namespace {

std::filesystem::path marker(std::string_view id) {
    // Use a case-insensitive-filesystem-safe name for each case-sensitive ID.
    constexpr std::string_view digits = "0123456789abcdef";
    std::string name;
    for (unsigned char value : id) {
        name += digits[value >> 4U];
        name += digits[value & 0xFU];
    }
    return name;
}

} // namespace

LocalAchievements::LocalAchievements(const std::vector<SteamAchievementRule>& rules,
                                     std::filesystem::path directory)
    : directory_(std::move(directory)) {
    for (const auto& entry : rules) {
        std::string error;
        if (!evaluator_.add_rule(entry.rule, error)) throw std::invalid_argument(error);
        std::error_code ec;
        if (!directory_.empty() && std::filesystem::is_directory(directory_ / marker(entry.rule.id), ec)) {
            evaluator_.mark_unlocked(entry.rule.id);
        }
    }
}

std::vector<std::string> LocalAchievements::sample(const Evaluator::ReadByte& read, std::string& error) {
    auto unlocked = evaluator_.evaluate(read);
    for (const auto& id : unlocked) {
        if (directory_.empty()) break;
        std::error_code ec;
        // Each award has an atomic, independent marker. Different processes
        // earning different awards need not replace a shared index file.
        std::filesystem::create_directories(directory_ / marker(id), ec);
        if (ec) error = "Could not persist local achievements: " + ec.message();
    }
    return unlocked;
}

} // namespace steamgb
