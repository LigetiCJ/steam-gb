// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/steam_achievements.hpp"

#include <filesystem>

namespace steamgb {

class LocalAchievements {
public:
    // Pending or completed local awards are never replayed to Steam.
    LocalAchievements(const std::vector<SteamAchievementRule>& rules, std::filesystem::path directory);
    [[nodiscard]] std::vector<std::string> sample(const Evaluator::ReadByte& read, std::string& error);

private:
    Evaluator evaluator_;
    std::filesystem::path directory_;
};

} // namespace steamgb
