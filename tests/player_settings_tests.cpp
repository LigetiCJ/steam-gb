// SPDX-License-Identifier: Apache-2.0

#include "frontend/settings.hpp"

#include <chrono>
#include <fstream>
#include <iostream>

int main() {
    namespace fs = std::filesystem;
    using namespace steamgb::frontend;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = fs::temp_directory_path() / ("steamgb-settings-" + std::to_string(stamp));
    if (!fs::create_directory(directory)) return 1;
    const auto path = directory / "settings.txt";
    Settings defaults;
    Settings changed;
    Settings loaded;
    changed.keys[4] = SDLK_V;
    changed.buttons[4] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    changed.fullscreen = true;
    changed.integer_scale = true;
    changed.achievements = false;
    changed.volume = 25;
    std::string error;
    const bool round_trip = load_settings(path, defaults, error) && defaults.volume == 100 &&
        save_settings(path, defaults, error) && save_settings(path, changed, error) &&
        load_settings(path, loaded, error) && loaded.keys == changed.keys &&
        loaded.buttons == changed.buttons && loaded.fullscreen && loaded.integer_scale &&
        !loaded.achievements && loaded.volume == 25;
    { std::ofstream malformed(path); malformed << "1 80 0 1 0\n42"; }
    const bool rejected = !load_settings(path, loaded, error) && loaded.volume == 25 &&
                         loaded.keys == changed.keys;
    fs::remove_all(directory);
    if (!round_trip || !rejected) {
        std::cerr << "Player settings did not round trip or reject a truncated file: " << error << '\n';
        return 1;
    }
}
