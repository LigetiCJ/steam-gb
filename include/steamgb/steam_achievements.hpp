// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/achievement_profile.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace steamgb {

struct SteamAchievementEvent {
    enum class Kind { achievement_stored, stats_stored };
    Kind kind;
    bool success;
    std::string api_name; // Empty for stats_stored.
};

// Achievement subset of the Steamworks client API. Each implementation is
// bound to one product and account; callers cannot switch App ID at runtime.
class SteamAchievementApi {
public:
    virtual ~SteamAchievementApi() = default;
    virtual bool initialize() = 0;
    virtual void shutdown() noexcept = 0;
    virtual bool get_achievement(std::string_view api_name, bool& unlocked) = 0;
    virtual bool set_achievement(std::string_view api_name) = 0;
    virtual bool store_stats() = 0;
    virtual std::vector<SteamAchievementEvent> run_callbacks() = 0;
    // Zero means no verified Steam account is available.
    virtual std::uint64_t account_id() const noexcept { return 0; }
};

struct SteamAchievementRule {
    Rule rule; // Only reviewed rules from the built-in product profile.
    std::string api_name;
};

class SteamAchievements final {
public:
    // The API must outlive this session. Initialization failure is nonfatal.
    SteamAchievements(SteamAchievementApi& api, std::vector<SteamAchievementRule> rules);
    ~SteamAchievements();
    SteamAchievements(const SteamAchievements&) = delete;
    SteamAchievements& operator=(const SteamAchievements&) = delete;

    // Called on the emulation thread. Pumps callbacks and submits new unlocks.
    void sample(const Evaluator::ReadByte& read_byte);
    // Dispatch acknowledgments while gameplay is paused without evaluating or submitting awards.
    void poll();
    // Retry failed submissions on a game checkpoint or other bounded cadence.
    void checkpoint();
    [[nodiscard]] bool steam_available() const noexcept { return available_; }
    [[nodiscard]] bool is_unlocked(std::string_view id) const noexcept;
    // Accepted by the client, possibly only in its offline cache.
    [[nodiscard]] bool is_stored(std::string_view id) const noexcept;

private:
    struct Entry {
        std::string rule_id;
        std::string api_name;
        bool hydrated{};
        bool staged{};
        bool stored{};
    };

    void hydrate();
    bool pump();
    void submit();

    SteamAchievementApi& api_;
    Evaluator evaluator_;
    std::vector<Entry> entries_;
    bool available_{};
    bool storing_{};
    bool hydration_attempted_{};
};

} // namespace steamgb
