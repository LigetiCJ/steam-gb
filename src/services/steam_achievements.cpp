// SPDX-License-Identifier: Apache-2.0

#include "steamgb/steam_achievements.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace steamgb {

SteamAchievements::SteamAchievements(
    SteamAchievementApi& api, std::vector<SteamAchievementRule> rules
) : api_(api) {
    for (auto& mapping : rules) {
        if (!is_valid_rule_id(mapping.api_name) ||
            std::any_of(entries_.begin(), entries_.end(), [&](const Entry& entry) {
                return entry.api_name == mapping.api_name;
            })) {
            throw std::invalid_argument("Invalid or duplicate Steam achievement API name");
        }
        auto id = mapping.rule.id;
        std::string error;
        if (!evaluator_.add_rule(std::move(mapping.rule), error)) {
            throw std::invalid_argument(error);
        }
        entries_.push_back({std::move(id), std::move(mapping.api_name)});
    }
    available_ = api_.initialize();
}

SteamAchievements::~SteamAchievements() {
    if (available_) api_.shutdown();
}

void SteamAchievements::hydrate() {
    hydration_attempted_ = true;
    for (auto& entry : entries_) {
        if (entry.hydrated) continue;
        bool unlocked = false;
        if (!api_.get_achievement(entry.api_name, unlocked)) continue;
        entry.hydrated = true;
        if (unlocked) {
            entry.stored = true;
            evaluator_.mark_unlocked(entry.rule_id);
        }
    }
}

bool SteamAchievements::pump() {
    bool completed = false;
    for (const auto& event : api_.run_callbacks()) {
        // UserAchievementStored is a per-award notification. Only the
        // UserStatsStored result completes (or fails) the submitted batch.
        if (event.kind != SteamAchievementEvent::Kind::stats_stored || !storing_) continue;
        storing_ = false;
        if (!event.success) continue;
        completed = true;
        for (auto& entry : entries_) {
            if (!entry.staged) continue;
            entry.stored = true;
            entry.staged = false;
        }
    }
    return completed;
}

void SteamAchievements::submit() {
    if (storing_) return;
    for (auto& entry : entries_) {
        if (entry.hydrated && !entry.stored && !entry.staged &&
            evaluator_.is_unlocked(entry.rule_id)) {
            entry.staged = api_.set_achievement(entry.api_name);
        }
    }
    if (std::any_of(entries_.begin(), entries_.end(),
                    [](const Entry& entry) { return entry.staged; })) {
        storing_ = api_.store_stats();
    }
}

void SteamAchievements::sample(const Evaluator::ReadByte& read_byte) {
    bool completed = false;
    if (available_) {
        completed = pump();
        if (!hydration_attempted_) hydrate();
    }
    const auto earned = evaluator_.evaluate(read_byte);
    if (available_ && (completed || !earned.empty())) submit();
}

void SteamAchievements::checkpoint() {
    if (!available_) return;
    pump();
    hydrate();
    submit();
}

void SteamAchievements::poll() {
    if (available_) pump();
}

bool SteamAchievements::is_unlocked(std::string_view id) const noexcept {
    return evaluator_.is_unlocked(id);
}

bool SteamAchievements::is_stored(std::string_view id) const noexcept {
    const auto entry = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& candidate) {
        return candidate.rule_id == id;
    });
    return entry != entries_.end() && entry->stored;
}

} // namespace steamgb
