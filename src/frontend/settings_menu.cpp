// SPDX-License-Identifier: Apache-2.0

#include "settings_menu.hpp"

#include <algorithm>
#include <vector>

namespace steamgb::frontend {
namespace {

constexpr int kBack = -1;
constexpr int kQuit = -2;
constexpr int kVisibleRows = 14;
constexpr float kFirstRow = 45;
constexpr float kRowHeight = 13;

// SDL's built-in menu font is ASCII. System input labels can be localized.
std::string menu_text(std::string_view text) {
    std::string display;
    for (unsigned char ch : text) {
        if (ch >= 32 && ch < 127) display.push_back(static_cast<char>(ch));
        else if ((ch & 0xC0U) != 0x80U) display.push_back('?');
        if (display.size() == 42) break;
    }
    return display;
}

float draw_menu(SDL_Renderer* renderer, const char* title, const char* hint,
                const std::vector<std::string>& entries, int selected, int first) {
    int width = 0;
    int height = 0;
    SDL_GetRenderOutputSize(renderer, &width, &height);
    const float scale = std::max(0.1F, std::min(width / 360.0F, height / 260.0F));
    SDL_SetRenderScale(renderer, scale, scale);
    SDL_SetRenderDrawColor(renderer, 20, 23, 29, 255);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, 230, 239, 255, 255);
    SDL_RenderDebugText(renderer, 12, 14, title);
    SDL_SetRenderDrawColor(renderer, 158, 178, 204, 255);
    SDL_RenderDebugText(renderer, 12, 29, hint);
    const int count = static_cast<int>(entries.size());
    for (int i = first; i < std::min(first + kVisibleRows, count); ++i) {
        const auto y = kFirstRow + kRowHeight * (i - first);
        if (i == selected) {
            const SDL_FRect row{8, y - 2, 344, kRowHeight};
            SDL_SetRenderDrawColor(renderer, 53, 71, 95, 255);
            SDL_RenderFillRect(renderer, &row);
        }
        SDL_SetRenderDrawColor(renderer, 230, 239, 255, 255);
        SDL_RenderDebugText(renderer, 12, y, menu_text(entries[i]).c_str());
    }
    if (count > kVisibleRows) {
        SDL_RenderDebugTextFormat(renderer, 12, 239, "%d / %d", selected + 1, count);
    }
    SDL_RenderPresent(renderer);
    SDL_SetRenderScale(renderer, 1, 1);
    return scale;
}

int choose(SDL_Renderer* renderer, const char* title, const char* hint,
           const std::vector<std::string>& entries, int& selected,
           const std::function<void()>& on_idle) {
    const auto count = static_cast<int>(entries.size());
    selected = std::clamp(selected, 0, count - 1);
    int first = std::max(0, selected - kVisibleRows + 1);
    for (;;) {
        first = std::clamp(first, std::max(0, selected - kVisibleRows + 1), selected);
        const float scale = draw_menu(renderer, title, hint, entries, selected, first);
        SDL_Event event;
        if (on_idle) {
            on_idle();
            if (!SDL_WaitEventTimeout(&event, 100)) continue;
        } else if (!SDL_WaitEvent(&event)) return kQuit;
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return kQuit;
        if (event.type == SDL_EVENT_KEY_DOWN) {
            switch (event.key.key) {
            case SDLK_ESCAPE: return kBack;
            case SDLK_RETURN: if (!event.key.repeat) return selected; break;
            case SDLK_UP: selected = std::max(selected - 1, 0); break;
            case SDLK_DOWN: selected = std::min(selected + 1, count - 1); break;
            case SDLK_PAGEUP: selected = std::max(selected - kVisibleRows, 0); break;
            case SDLK_PAGEDOWN: selected = std::min(selected + kVisibleRows, count - 1); break;
            default: break;
            }
        } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            switch (event.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_EAST: return kBack;
            case SDL_GAMEPAD_BUTTON_SOUTH: return selected;
            case SDL_GAMEPAD_BUTTON_DPAD_UP: selected = std::max(selected - 1, 0); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: selected = std::min(selected + 1, count - 1); break;
            default: break;
            }
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
            float x = 0;
            float y = 0;
            SDL_RenderCoordinatesFromWindow(renderer, event.button.x, event.button.y, &x, &y);
            y = y / scale - kFirstRow;
            if (x / scale >= 8 && x / scale < 352 && y >= 0 && y < kVisibleRows * kRowHeight) {
                const auto index = first + static_cast<int>(y / kRowHeight);
                if (index < count) return selected = index;
            }
        }
    }
}

template<class T>
void update_binding(std::array<T, 8>& bindings, std::size_t index, T value) {
    const auto previous = std::find(bindings.begin(), bindings.end(), value);
    if (previous != bindings.end()) std::swap(*previous, bindings[index]);
    else bindings[index] = value;
}

bool remap(SDL_Renderer* renderer, Settings& settings, std::size_t index, bool keyboard,
           const std::function<void()>& on_idle) {
    const std::vector<std::string> rows{std::string(kButtonNames[index])};
    for (;;) {
        draw_menu(renderer, "Change control", keyboard ? "Press a key (Esc cancels)"
                                                      : "Press a controller button (Esc cancels)", rows, 0, 0);
        SDL_Event event;
        if (on_idle) {
            on_idle();
            if (!SDL_WaitEventTimeout(&event, 100)) continue;
        } else if (!SDL_WaitEvent(&event)) return false;
        if (event.type == SDL_EVENT_QUIT ||
            event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return false;
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            if (event.key.key == SDLK_ESCAPE) return true;
            if (keyboard && event.key.key != SDLK_F1 && event.key.key != SDLK_UNKNOWN) {
                update_binding(settings.keys, index, event.key.key);
                return true;
            }
        }
        if (!keyboard && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
            event.gbutton.button != SDL_GAMEPAD_BUTTON_GUIDE) {
            update_binding(settings.buttons, index, static_cast<SDL_GamepadButton>(event.gbutton.button));
            return true;
        }
    }
}

void persist(SDL_Window* window, const std::filesystem::path& file, const Settings& changed,
             Settings& settings) {
    std::string error;
    if (save_settings(file, changed, error)) settings = changed;
    else SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Settings not saved", error.c_str(), window);
}

} // namespace

bool show_settings(SDL_Window* window, SDL_Renderer* renderer, Settings& settings,
                   const std::filesystem::path& settings_file, const std::function<void()>& on_idle) {
    int selected = 0;
    for (;;) {
        std::vector<std::string> rows{
            "Done", "Volume: " + std::to_string(settings.volume) + "%",
            settings.integer_scale ? "Screen scale: integer" : "Screen scale: fit",
            settings.achievements ? "Achievement tracking: on" : "Achievement tracking: off",
            settings.fullscreen ? "Fullscreen: on" : "Fullscreen: off",
            "Reset controls"
        };
        constexpr int kFirstKey = 6;
        constexpr int kFirstPad = kFirstKey + kButtonNames.size();
        for (std::size_t i = 0; i < kButtonNames.size(); ++i) {
            rows.emplace_back("Key " + std::string(kButtonNames[i]) + ": " + SDL_GetKeyName(settings.keys[i]));
        }
        for (std::size_t i = 0; i < kButtonNames.size(); ++i) {
            const auto* name = SDL_GetGamepadStringForButton(settings.buttons[i]);
            rows.emplace_back("Pad " + std::string(kButtonNames[i]) + ": " + (name ? name : "unknown"));
        }
        const auto action = choose(renderer, "Settings", "Arrows/Enter or D-pad/A; Esc to return", rows, selected, on_idle);
        if (action <= 0) return action != kQuit;
        auto changed = settings;
        switch (action) {
        case 1: changed.volume = settings.volume == 100 ? 0 : std::min(100, settings.volume + 25); break;
        case 2: changed.integer_scale = !settings.integer_scale; break;
        case 3: changed.achievements = !settings.achievements; break;
        case 4: changed.fullscreen = !settings.fullscreen; break;
        case 5:
            changed.keys = Settings{}.keys;
            changed.buttons = Settings{}.buttons;
            break;
        default:
            const bool keyboard = action < kFirstPad;
            if (!remap(renderer, changed, action - (keyboard ? kFirstKey : kFirstPad), keyboard, on_idle)) return false;
            if (changed.keys == settings.keys && changed.buttons == settings.buttons) continue;
            break;
        }
        persist(window, settings_file, changed, settings);
    }
}

} // namespace steamgb::frontend
