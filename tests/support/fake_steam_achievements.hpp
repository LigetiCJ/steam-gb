// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/steam_achievements.hpp"

#include <set>
#include <utility>

namespace steamgb::test {

using AchievementNames = std::set<std::string, std::less<>>;

// Represents one account's license, published catalog, and Steam client cache
// for a single App ID. Keep it alive across sessions to simulate a relaunch.
struct FakeSteamClient {
    AchievementNames published;
    AchievementNames cached;
    AchievementNames server;
    bool running{true};
    bool owns_app{true};
    bool online{true};
    bool stats_ready{true};

    void reconnect() {
        online = true;
        server.insert(cached.begin(), cached.end());
        cached.insert(server.begin(), server.end());
    }
};

class FakeSteamAchievements final : public SteamAchievementApi {
public:
    explicit FakeSteamAchievements(FakeSteamClient& client) : client_(client) {}

    bool initialize() override {
        ++init_calls;
        active_ = client_.running && client_.owns_app;
        if (active_ && client_.online) client_.reconnect();
        return active_;
    }

    void shutdown() noexcept override {
        ++shutdown_calls;
        active_ = false;
        staged_.clear();
        in_flight_.clear();
        storing_ = false;
    }

    bool get_achievement(std::string_view api_name, bool& unlocked) override {
        if (!usable(api_name)) return false;
        unlocked = client_.cached.contains(api_name) || staged_.contains(api_name);
        return true;
    }

    bool set_achievement(std::string_view api_name) override {
        set_requests.emplace_back(api_name);
        if (std::exchange(reject_next_set, false) || !usable(api_name)) return false;
        if (!client_.cached.contains(api_name)) staged_.emplace(api_name);
        return true;
    }

    bool store_stats() override {
        ++store_calls;
        if (std::exchange(reject_next_store, false) || !active_ || !client_.running ||
            !client_.stats_ready || storing_) {
            return false;
        }
        storing_ = true;
        in_flight_ = staged_;
        return true;
    }

    std::vector<SteamAchievementEvent> run_callbacks() override {
        ++callback_pumps;
        if (!active_ || !storing_ || hold_callbacks) return {};
        storing_ = false;
        const bool success = !std::exchange(fail_next_store_callback, false) &&
                             client_.running && client_.stats_ready;
        std::vector<SteamAchievementEvent> events;
        if (success) {
            for (const auto& name : in_flight_) {
                client_.cached.insert(name);
                if (client_.online) client_.server.insert(name);
                staged_.erase(name);
                events.push_back({SteamAchievementEvent::Kind::achievement_stored, true, name});
                ++notifications;
            }
        }
        in_flight_.clear();
        events.push_back({SteamAchievementEvent::Kind::stats_stored, success, {}});
        return events;
    }

    std::vector<std::string> set_requests;
    unsigned init_calls{};
    unsigned shutdown_calls{};
    unsigned store_calls{};
    unsigned callback_pumps{};
    unsigned notifications{};
    bool reject_next_set{};
    bool reject_next_store{};
    bool fail_next_store_callback{};
    bool hold_callbacks{};

private:
    [[nodiscard]] bool usable(std::string_view api_name) const {
        return active_ && client_.running && client_.stats_ready &&
               client_.published.contains(api_name);
    }

    FakeSteamClient& client_;
    AchievementNames staged_;
    AchievementNames in_flight_;
    bool active_{};
    bool storing_{};
};

} // namespace steamgb::test
