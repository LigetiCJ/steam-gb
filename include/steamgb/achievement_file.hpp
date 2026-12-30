// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/steam_achievements.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace steamgb {

// A "-" mapping is local-only. Reading a profile never authorizes Steam awards;
// only product builds may supply their compiled mappings to the Steam session.
bool parse_achievement_profile(std::string_view text,
                               std::vector<SteamAchievementRule>& rules, std::string& error);
bool load_achievement_profile(const std::filesystem::path& path,
                              std::vector<SteamAchievementRule>& rules, std::string& error);

} // namespace steamgb
