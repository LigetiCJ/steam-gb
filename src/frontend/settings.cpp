// SPDX-License-Identifier: Apache-2.0

#include "settings.hpp"

#include <fstream>
#include <utility>

namespace steamgb::frontend {

std::filesystem::path utf8_path(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

bool load_settings(const std::filesystem::path& path, Settings& settings, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && !ec) return true;
    if (!std::filesystem::is_regular_file(path, ec) ||
        std::filesystem::file_size(path, ec) > 32'768 || ec) {
        error = "Settings must be a readable file of at most 32 KiB.";
        return false;
    }

    std::ifstream input(path);
    Settings parsed;
    int version = 0;
    if (input >> version >> parsed.volume >> parsed.integer_scale >> parsed.achievements >> parsed.fullscreen &&
        version == 1 && parsed.volume >= 0 && parsed.volume <= 100) {
        for (auto& key : parsed.keys) input >> key;
        for (auto& button : parsed.buttons) {
            int value = -1;
            if (!(input >> value) || value < 0 || value >= SDL_GAMEPAD_BUTTON_COUNT) {
                input.setstate(std::ios::failbit);
                break;
            }
            button = static_cast<SDL_GamepadButton>(value);
        }
        if (input && (input >> std::ws).eof() && !input.bad()) {
            settings = std::move(parsed);
            return true;
        }
    }
    error = "Settings are invalid or use an unsupported version.";
    return false;
}

bool save_settings(const std::filesystem::path& path, const Settings& settings, std::string& error) {
    if (path.empty()) {
        error = "The settings directory is unavailable.";
        return false;
    }
    std::error_code ec;
    // Create a private staging directory next to the destination so concurrent
    // sessions never write to the same temporary file.
    const auto staging = path.parent_path() /
        ("settings-" + std::to_string(SDL_GetPerformanceCounter()) + ".tmp");
    if (!std::filesystem::create_directory(staging, ec)) {
        error = "Could not create a temporary settings directory.";
        return false;
    }
    const auto temporary = staging / "settings.txt";
    std::ofstream output(temporary, std::ios::trunc);
    output << "1 " << settings.volume << ' ' << settings.integer_scale << ' '
           << settings.achievements << ' ' << settings.fullscreen << '\n';
    for (auto key : settings.keys) output << key << ' ';
    output << '\n';
    for (auto button : settings.buttons) output << static_cast<int>(button) << ' ';
    output << '\n';
    output.close();
    if (output) std::filesystem::rename(temporary, path, ec);
    const bool saved = output && !ec;
    if (!saved) {
        error = "Could not replace the settings file.";
        std::filesystem::remove(temporary, ec);
    }
    std::filesystem::remove(staging, ec);
    return saved;
}

} // namespace steamgb::frontend
