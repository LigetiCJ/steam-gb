// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "settings.hpp"

#include <functional>

namespace steamgb::frontend {

// False means the user closed the application while in settings.
bool show_settings(SDL_Window* window, SDL_Renderer* renderer, Settings& settings,
                   const std::filesystem::path& settings_file,
                   const std::function<void()>& on_idle = {});

} // namespace steamgb::frontend
