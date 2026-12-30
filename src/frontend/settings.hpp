// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace steamgb::frontend {

constexpr std::array<std::string_view, 8> kButtonNames{
    "Right", "Left", "Up", "Down", "A", "B", "Select", "Start"
};

struct Settings {
    std::array<SDL_Keycode, 8> keys{
        SDLK_RIGHT, SDLK_LEFT, SDLK_UP, SDLK_DOWN, SDLK_Z, SDLK_X, SDLK_BACKSPACE, SDLK_RETURN
    };
    std::array<SDL_GamepadButton, 8> buttons{
        SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
        SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START
    };
    int volume{100};
    bool integer_scale{};
    bool achievements{true};
    bool fullscreen{};
};

std::filesystem::path utf8_path(std::string_view text);
bool load_settings(const std::filesystem::path& path, Settings& settings, std::string& error);
bool save_settings(const std::filesystem::path& path, const Settings& settings, std::string& error);

} // namespace steamgb::frontend
