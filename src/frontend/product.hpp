// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "steamgb/cartridge.hpp"
#include "steamgb/steam_achievements.hpp"

#include <filesystem>
#include <memory>

namespace steamgb::frontend {

bool is_approved_rom(const Cartridge& cartridge);

#ifdef STEAMGB_HAS_STEAMWORKS
std::unique_ptr<SteamAchievementApi> make_steamworks_api(const std::filesystem::path& sdl_base);
#endif

} // namespace steamgb::frontend
