// SPDX-License-Identifier: Apache-2.0

#include "steamgb/achievement_file.hpp"
#include "steamgb/battery_save.hpp"
#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/local_achievements.hpp"
#include "steamgb/local_link.hpp"
#include "steamgb/memory_bus.hpp"
#include "frontend/settings_menu.hpp"

#ifdef STEAMGB_PRODUCT_BUILD
#include "frontend/product.hpp"
#include "product_config.hpp"
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Button = steamgb::MemoryBus::JoypadButton;
using steamgb::frontend::Settings;
using steamgb::frontend::utf8_path;

constexpr std::size_t kWidth = 160;
constexpr std::size_t kHeight = 144;
constexpr std::size_t kRgbaBytes = kWidth * kHeight * 4;
constexpr long double kDmgClockHz = 4'194'304.0L;
constexpr int kAudioSampleRate = 48'000;
constexpr std::array<Button, 8> kButtons{
    Button::right, Button::left, Button::up, Button::down,
    Button::a, Button::b, Button::select, Button::start,
};

using AudioStream = std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)>;
static_assert(offsetof(steamgb::Apu::StereoSample, right) == sizeof(std::int16_t));
static_assert(sizeof(steamgb::Apu::StereoSample) == 2 * sizeof(std::int16_t));

struct RomSelection {
    std::string path;
    std::string error;
    std::atomic<bool> finished{};
};

void SDLCALL receive_rom_selection(void* userdata, const char* const* files, int) {
    auto& selection = *static_cast<RomSelection*>(userdata);
    if (!files) {
        selection.error = SDL_GetError();
        if (selection.error.empty()) selection.error = "Could not open the file picker.";
    } else if (*files) {
        selection.path = *files;
    }
    selection.finished.store(true, std::memory_order_release);
}

std::string pick_rom(std::string& error) {
    constexpr SDL_DialogFileFilter filters[]{{"Game Boy ROM", "gb;gbc"}};
    RomSelection selection;
    SDL_ShowOpenFileDialog(receive_rom_selection, &selection, nullptr, filters, 1, nullptr, false);
    SDL_Event event;
    while (!selection.finished.load(std::memory_order_acquire)) {
        SDL_WaitEventTimeout(&event, 50);
    }
    error = std::move(selection.error);
    return std::move(selection.path);
}

std::string_view trim(std::string_view text) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto first = text.find_first_not_of(whitespace);
    return first == std::string_view::npos
        ? std::string_view{}
        : text.substr(first, text.find_last_not_of(whitespace) - first + 1);
}

bool has_rom_extension(const std::filesystem::path& path) {
    auto extension = path.extension().u8string();
    for (auto& letter : extension) {
        if (letter >= u8'A' && letter <= u8'Z') letter += u8'a' - u8'A';
    }
    return extension == u8".gb" || extension == u8".gbc";
}

std::filesystem::path startup_directory() {
    const auto* base = SDL_GetBasePath();
    if (!base) throw std::runtime_error(SDL_GetError());
    // SDL returns a trailing separator, so remove the empty final component.
    auto directory = utf8_path(base).parent_path();
#ifdef __APPLE__
    // For the packaged app, look beside the .app rather than inside it.
    if (directory.filename() == "Resources" && directory.parent_path().filename() == "Contents") {
        const auto bundle = directory.parent_path().parent_path();
        if (bundle.extension() == ".app") directory = bundle.parent_path();
    }
#endif
    return directory;
}

#ifndef STEAMGB_PRODUCT_BUILD
std::filesystem::path startup_rom() {
    auto directory = startup_directory();
    const auto config_path = directory / "steamapp.ini";
    if (std::filesystem::exists(config_path)) {
        if (!std::filesystem::is_regular_file(config_path)) {
            throw std::runtime_error("steamapp.ini must be a regular file.");
        }
        std::ifstream config(config_path);
        if (!config) throw std::runtime_error("Could not read steamapp.ini.");

        std::filesystem::path rom;
        std::string line;
        bool first_line = true;
        while (std::getline(config, line)) {
            std::string_view entry = line;
            if (first_line && entry.starts_with("\xEF\xBB\xBF")) entry.remove_prefix(3);
            first_line = false;
            entry = trim(entry);
            if (entry.empty() || entry.starts_with('#') || entry.starts_with(';')) continue;
            const auto separator = entry.find('=');
            if (separator == std::string_view::npos || trim(entry.substr(0, separator)) != "rom" ||
                !rom.empty()) {
                throw std::runtime_error("steamapp.ini accepts one setting: rom=path/to/game.gbc");
            }
            auto value = trim(entry.substr(separator + 1));
            if (value.size() >= 2 && value.starts_with('"') && value.ends_with('"')) {
                value = value.substr(1, value.size() - 2);
            }
            const auto path = utf8_path(value);
            if (!has_rom_extension(path)) {
                throw std::runtime_error("The rom setting in steamapp.ini must point to a .gb or .gbc file.");
            }
            if (path.has_root_path() && !path.is_absolute()) {
                throw std::runtime_error("The rom setting in steamapp.ini must use a relative or fully qualified path.");
            }
            rom = directory / path;
        }
        if (!config.eof()) throw std::runtime_error("Could not finish reading steamapp.ini.");
        if (rom.empty()) throw std::runtime_error("steamapp.ini has no rom setting.");
        if (!std::filesystem::is_regular_file(rom)) {
            throw std::runtime_error("The ROM selected in steamapp.ini was not found.");
        }
        return rom;
    }

    std::filesystem::path first;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto name = entry.path().filename();
        if (has_rom_extension(name) && (first.empty() || name < first) && entry.is_regular_file()) {
            first = name;
        }
    }
    return first.empty() ? first : directory / first;
}
#endif

struct InputState {
    std::array<bool, kButtons.size()> keyboard{};
    std::array<bool, kButtons.size()> gamepad{};

    void apply(steamgb::MemoryBus& bus) const noexcept {
        for (std::size_t i = 0; i < kButtons.size(); ++i) {
            bus.set_joypad_button(kButtons[i], keyboard[i] || gamepad[i]);
        }
    }
};

void reset_cpu(steamgb::Cpu& cpu, const steamgb::Cartridge& cartridge,
               steamgb::Model model, bool compatibility) {
    if (compatibility) cpu.reset_cgb_compatibility(cartridge.cgb_compatibility_title_checksum());
    else if (model == steamgb::Model::cgb) cpu.reset_cgb();
    else cpu.reset_dmg();
}

struct LinkedPlayer {
    LinkedPlayer(const steamgb::Cartridge& game, steamgb::Model model, bool compatibility,
                 steamgb::MemoryBus& first)
        : cartridge(game), save(cartridge), bus(cartridge, model, compatibility), cable(first, bus) {
        reset_cpu(cpu, cartridge, model, compatibility);
    }

    steamgb::Cartridge cartridge;
    steamgb::BatterySave save;
    steamgb::MemoryBus bus;
    steamgb::Cpu cpu;
    steamgb::LocalLinkCable cable;
    InputState input;
    long double budget{};
};

constexpr std::array<SDL_Keycode, 8> kLinkKeys{
    SDLK_D, SDLK_A, SDLK_W, SDLK_S, SDLK_F, SDLK_G, SDLK_Q, SDLK_E
};

template<class T>
void update_control(const std::array<T, 8>& bindings, std::array<bool, 8>& pressed,
                    T control, bool down) {
    const auto it = std::find(bindings.begin(), bindings.end(), control);
    if (it != bindings.end()) pressed[static_cast<std::size_t>(it - bindings.begin())] = down;
}

void clear_gamepad(InputState& input) noexcept {
    input.gamepad.fill(false);
}

AudioStream open_audio_stream() {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::cerr << "Warning: audio initialization failed; continuing silently: "
                  << SDL_GetError() << '\n';
        return AudioStream(nullptr, SDL_DestroyAudioStream);
    }

    const SDL_AudioSpec spec{
        SDL_AUDIO_S16,
        2,
        kAudioSampleRate,
    };
    AudioStream stream(
        SDL_OpenAudioDeviceStream(
            SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr
        ),
        SDL_DestroyAudioStream
    );
    if (!stream) {
        std::cerr << "Warning: could not open audio device; continuing silently: "
                  << SDL_GetError() << '\n';
        return stream;
    }
    if (!SDL_ResumeAudioStreamDevice(stream.get())) {
        std::cerr << "Warning: could not start audio playback; continuing silently: "
                  << SDL_GetError() << '\n';
        stream.reset();
    }
    return stream;
}

void push_audio_samples(steamgb::MemoryBus& bus, AudioStream& stream) {
    const auto samples = bus.take_audio_samples();
    if (!stream || samples.empty()) {
        return;
    }

    constexpr std::size_t max_frames_per_push =
        static_cast<std::size_t>(std::numeric_limits<int>::max()) /
        sizeof(steamgb::Apu::StereoSample);
    std::size_t offset = 0;
    while (offset < samples.size()) {
        const std::size_t frame_count = std::min(
            max_frames_per_push, samples.size() - offset
        );
        const int byte_count = static_cast<int>(
            frame_count * sizeof(steamgb::Apu::StereoSample)
        );
        if (!SDL_PutAudioStreamData(stream.get(), samples.data() + offset, byte_count)) {
            std::cerr << "Warning: could not queue audio samples; continuing silently: "
                      << SDL_GetError() << '\n';
            stream.reset();
            return;
        }
        offset += frame_count;
    }
}

void open_first_gamepad(
    std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>& gamepad,
    SDL_JoystickID& gamepad_id,
    SDL_JoystickID reserved = 0
) {
    if (gamepad) {
        return;
    }

    int count = 0;
    SDL_JoystickID* devices = SDL_GetGamepads(&count);
    if (devices == nullptr) {
        return;
    }
    for (int i = 0; i < count && !gamepad; ++i) {
        if (devices[i] == reserved) continue;
        gamepad.reset(SDL_OpenGamepad(devices[i]));
        if (gamepad) {
            gamepad_id = SDL_GetGamepadID(gamepad.get());
        }
    }
    SDL_free(devices);
}

void render_frame(SDL_Renderer* renderer, SDL_Texture* texture, SDL_Texture* linked_texture,
                  bool integer_scale,
                  const std::string& notice) {
    int output_width = 0;
    int output_height = 0;
    if (!SDL_GetRenderOutputSize(renderer, &output_width, &output_height)) {
        throw std::runtime_error(SDL_GetError());
    }
    if (output_width <= 0 || output_height <= 0) {
        return;
    }

    const auto screens = linked_texture ? 2.0F : 1.0F;
    auto scale = std::min(
        static_cast<float>(output_width) / (kWidth * screens),
        static_cast<float>(output_height) / static_cast<float>(kHeight)
    );
    if (integer_scale && scale >= 1.0F) scale = static_cast<float>(static_cast<int>(scale));
    const float draw_width = static_cast<float>(kWidth) * scale;
    const float draw_height = static_cast<float>(kHeight) * scale;
    SDL_FRect destination{
        (static_cast<float>(output_width) - draw_width * screens) / 2.0F,
        (static_cast<float>(output_height) - draw_height) / 2.0F,
        draw_width,
        draw_height,
    };

    if (!SDL_SetRenderDrawColor(renderer, 16, 18, 22, 255) ||
        !SDL_RenderClear(renderer) ||
        !SDL_RenderTexture(renderer, texture, nullptr, &destination)) {
        throw std::runtime_error(SDL_GetError());
    }
    if (linked_texture) {
        destination.x += draw_width;
        if (!SDL_RenderTexture(renderer, linked_texture, nullptr, &destination)) {
            throw std::runtime_error(SDL_GetError());
        }
    }
    if (!notice.empty()) {
        const SDL_FRect banner{8, 8, static_cast<float>(notice.size() * 8 + 16), 24};
        SDL_SetRenderDrawColor(renderer, 20, 23, 29, 255);
        SDL_RenderFillRect(renderer, &banner);
        SDL_SetRenderDrawColor(renderer, 230, 239, 255, 255);
        SDL_RenderDebugText(renderer, 16, 16, notice.c_str());
    }
    if (!SDL_RenderPresent(renderer)) throw std::runtime_error(SDL_GetError());
}

} // namespace

int main(int argc, char** argv) {
    const char* import_path = nullptr;
    const char* profile_path = nullptr;
    bool replace_save = false;
    bool import_battery = false;
    bool local_link = false;
    std::optional<steamgb::Model> requested_model;
    auto mapper = steamgb::MapperOverride::automatic;
    const auto usage = [] {
        std::cout << "Without arguments, Steam GB opens the ROM in steamapp.ini, the first\n"
                     "nearby .gb or .gbc file, or a file picker if neither exists.\n"
                     "Usage: steam-gb <game.gb|game.gbc> "
                     "[--model dmg|cgb] [--mapper mbc30|m161|wisdom-tree] "
                     "[--import-save <raw.sav> | --import-battery <battery.sgb>] [--replace-save]\n"
                     "         [--achievements <profile>] [--local-link]\n"
                     "       steam-gb --local-link\n"
                     "       steam-gb --help | --version\n";
    };
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        usage();
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << "Steam GB " STEAMGB_VERSION "\n";
        return 0;
    }
    const auto invalid_arguments = [&] {
        usage();
        return 2;
    };
    const bool automatic_launch = argc < 2 || std::string_view(argv[1]) == "--local-link";
    for (int i = automatic_launch ? 1 : 2; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (option == "--local-link" && !local_link) {
            local_link = true;
            continue;
        }
        if (option == "--replace-save" && !replace_save) {
            replace_save = true;
            continue;
        }
        if (++i >= argc) return invalid_arguments();
        const std::string_view value(argv[i]);
        if ((option == "--import-save" || option == "--import-battery") && !import_path) {
            import_path = argv[i];
            import_battery = option == "--import-battery";
        } else if (option == "--achievements" && !profile_path) {
            profile_path = argv[i];
        } else if (option == "--model" && !requested_model) {
            if (value == "dmg") requested_model = steamgb::Model::dmg;
            else if (value == "cgb") requested_model = steamgb::Model::cgb;
            else return invalid_arguments();
        } else if (option == "--mapper" && mapper == steamgb::MapperOverride::automatic) {
            if (value == "mbc30") mapper = steamgb::MapperOverride::mbc30;
            else if (value == "m161") mapper = steamgb::MapperOverride::m161;
            else if (value == "wisdom-tree") mapper = steamgb::MapperOverride::wisdom_tree;
            else return invalid_arguments();
        } else {
            return invalid_arguments();
        }
    }
    if (replace_save && !import_path) return invalid_arguments();
#ifdef STEAMGB_PRODUCT_BUILD
    if (profile_path || requested_model || mapper != steamgb::MapperOverride::automatic) {
        std::cerr << "The bundled product uses its approved hardware settings and achievement profile.\n";
        return 2;
    }
#endif

    struct SdlLifetime {
        ~SdlLifetime() { SDL_Quit(); }
    };
    const SdlLifetime sdl;
    SDL_SetAppMetadata("Steam GB", STEAMGB_VERSION, "com.steamgb.player");
    std::string error;
    const auto report_launch_error = [&](const char* title, const std::string& message) {
        std::cerr << title << ": " << message << '\n';
        if (automatic_launch) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message.c_str(), nullptr);
        return 1;
    };
    std::filesystem::path rom_path;
    bool picker_opened = false;
    if (automatic_launch) {
        try {
#ifdef STEAMGB_PRODUCT_BUILD
            rom_path = startup_directory() / steamgb::frontend::kProductRomName;
#else
            rom_path = startup_rom();
#endif
        } catch (const std::exception& exception) {
            return report_launch_error("Unable to select a ROM", exception.what());
        }
        if (rom_path.empty()) {
            if (!SDL_Init(SDL_INIT_VIDEO)) {
                return report_launch_error("Video initialization failed", SDL_GetError());
            }
            picker_opened = true;
            rom_path = utf8_path(pick_rom(error));
            if (rom_path.empty()) {
                return error.empty() ? 0 : report_launch_error("Unable to choose a ROM", error);
            }
        }
    } else {
        rom_path = utf8_path(argv[1]);
    }
    steamgb::Cartridge cartridge;
    if (!steamgb::Cartridge::load(rom_path, cartridge, error, mapper)) {
        return report_launch_error("Unable to load cartridge", error);
    }
#ifdef STEAMGB_PRODUCT_BUILD
    if (!steamgb::frontend::is_approved_rom(cartridge)) {
        return report_launch_error("Unable to load cartridge", "This build only runs its own bundled ROM.");
    }
#endif

    const auto& header = cartridge.header();
    const bool color_capable = (header.cgb_flag & 0x80U) != 0;
    const auto model = requested_model.value_or(
        color_capable ? steamgb::Model::cgb : steamgb::Model::dmg);
    if (model == steamgb::Model::dmg && (header.cgb_flag & 0xC0U) == 0xC0U) {
        std::cerr << "This cartridge requires Game Boy Color hardware.\n";
        return 1;
    }
    std::cout << "Loaded: " << header.title << '\n'
              << "ROM bytes: " << header.declared_rom_size << '\n'
              << "Cartridge type: 0x" << std::hex
              << static_cast<unsigned int>(header.type_code) << std::dec << '\n'
              << "Cartridge RAM bytes: " << header.ram_size << '\n'
              << "CGB-compatible: " << ((header.cgb_flag & 0x80U) != 0 ? "yes" : "no")
              << '\n'
              << "Header checksum: " << (header.header_checksum_valid ? "valid" : "invalid")
               << '\n';

    std::string app_preferences = "SteamGB";
#ifdef STEAMGB_PRODUCT_BUILD
    if (steamgb::frontend::kProductAppId != 0) {
        app_preferences = "Steam-" + std::to_string(steamgb::frontend::kProductAppId);
    }
#endif
    const std::unique_ptr<char, decltype(&SDL_free)> preference_path(
        SDL_GetPrefPath("SteamGB", app_preferences.c_str()), SDL_free);
    const auto preferences = preference_path ? utf8_path(preference_path.get()) : std::filesystem::path{};
    const auto settings_file = preferences.empty() ? std::filesystem::path{} : preferences / "settings.txt";
    Settings settings;
    if (!settings_file.empty() && !steamgb::frontend::load_settings(settings_file, settings, error)) {
        std::cerr << "Warning: " << error << " Using default settings.\n";
    }
    std::vector<steamgb::SteamAchievementRule> rules;
#ifdef STEAMGB_PRODUCT_BUILD
    if (!steamgb::frontend::kProductProfile.empty() &&
        !steamgb::parse_achievement_profile(steamgb::frontend::kProductProfile, rules, error)) {
        std::cerr << "Warning: " << error << " Continuing without achievements.\n";
    }
#else
    auto profile = rom_path;
    profile += ".achievements";
    if (profile_path) profile = utf8_path(profile_path);
    std::error_code profile_error;
    const auto has_profile = std::filesystem::exists(profile, profile_error);
    if ((profile_path || has_profile || profile_error) &&
        !steamgb::load_achievement_profile(profile, rules, error)) {
        if (profile_path) return report_launch_error("Unable to load achievements", error);
        std::cerr << "Warning: " << error << " Continuing without local achievements.\n";
    }
#endif
    std::uint64_t steam_account = 0;
#ifdef STEAMGB_HAS_STEAMWORKS
    std::vector<steamgb::SteamAchievementRule> steam_rules;
    for (const auto& rule : rules) {
        if (!rule.api_name.empty()) steam_rules.push_back(rule);
    }
    std::unique_ptr<steamgb::SteamAchievementApi> steam_api;
    std::unique_ptr<steamgb::SteamAchievements> steam_achievements;
    if (const auto* base = SDL_GetBasePath()) {
        steam_api = steamgb::frontend::make_steamworks_api(utf8_path(base).parent_path());
        try {
            steam_achievements = std::make_unique<steamgb::SteamAchievements>(*steam_api, std::move(steam_rules));
            steam_account = steam_api->account_id();
        } catch (const std::invalid_argument& exception) {
            std::cerr << "Steam achievements disabled: " << exception.what() << '\n';
        }
    }
    if (!steam_account) {
        std::cerr << "Steam unavailable; using the separate standalone save folder.\n";
    }
#endif

    auto save_root = preferences / "saves";
    auto award_root = preferences / "achievements";
#ifdef STEAMGB_PRODUCT_BUILD
    if (steamgb::frontend::kProductAppId != 0) {
        const auto owner = steam_account ? std::to_string(steam_account) : "standalone";
        save_root /= owner;
        award_root /= owner;
    }
#endif
    std::filesystem::path awards;
    if (!preferences.empty()) {
        std::ostringstream rom_id;
        rom_id << std::hex << cartridge.rom_identifier();
        awards = award_root / rom_id.str();
    }
    steamgb::LocalAchievements local_achievements(rules, awards);

    const bool compatibility = model == steamgb::Model::cgb && !color_capable;
    steamgb::MemoryBus bus(cartridge, model, compatibility);
    steamgb::Cpu cpu;
    reset_cpu(cpu, cartridge, model, compatibility);
    // Player two gets the same ROM but an independent copy of cartridge RAM.
    // Create the peer before loading player one's battery data.
    auto linked = local_link ? std::make_unique<LinkedPlayer>(cartridge, model, compatibility, bus) : nullptr;
    steamgb::BatterySave save(cartridge);
    if (header.battery_backed && (header.ram_size != 0 || header.rtc_backed)) {
        if (preferences.empty()) {
            return report_launch_error("Could not resolve the save directory", SDL_GetError());
        }
        if (!save.open(save_root, error)) {
            return report_launch_error("Unable to load battery save", error);
        }
        if (steam_account) std::cout << "Battery save loaded for the current Steam account.\n";
        else std::cout << "Battery save: " << save.path() << '\n';
        if (linked && !linked->save.open(save_root / "player-two", error)) {
            return report_launch_error("Unable to load player two's battery save", error);
        }
    }
    if (import_path) {
        const auto file = utf8_path(import_path);
        const bool imported = import_battery ? save.import_battery(file, replace_save, error)
                                             : save.import_ram(file, replace_save, error);
        if (!imported) {
            std::cerr << "Unable to import save: " << error << '\n';
            return 1;
        }
        std::cout << "Imported " << (import_battery ? "complete cartridge save" : "raw cartridge RAM")
                  << " for " << header.title << '\n';
    }

    if (!SDL_Init(SDL_INIT_GAMEPAD | (picker_opened ? 0 : SDL_INIT_VIDEO))) {
        return report_launch_error("SDL initialization failed", SDL_GetError());
    }

    const int result = [&]() -> int {
        // Keep the stream scoped inside the runtime so it is destroyed before SDL_Quit().
        AudioStream audio_stream = open_audio_stream();
        if (audio_stream) SDL_SetAudioStreamGain(audio_stream.get(), settings.volume / 100.0F);

        const std::string title = "Steam GB — " + header.title + (linked ? " [Local link]" : "");
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow(title.c_str(), linked ? 960 : 640, linked ? 432 : 576, SDL_WINDOW_RESIZABLE),
            SDL_DestroyWindow
        );
        if (!window) {
            std::cerr << "Could not create application window: " << SDL_GetError() << '\n';
            return 1;
        }
        if (settings.fullscreen) SDL_SetWindowFullscreen(window.get(), true);

        std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
            SDL_CreateRenderer(window.get(), nullptr),
            SDL_DestroyRenderer
        );
        if (!renderer) {
            std::cerr << "Could not create application renderer: " << SDL_GetError() << '\n';
            return 1;
        }

        using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
        const auto new_screen = [&](const steamgb::MemoryBus& screen) {
            Texture texture(SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_RGBA32,
                             SDL_TEXTUREACCESS_STREAMING, kWidth, kHeight), SDL_DestroyTexture);
            if (texture && (!SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST) ||
                !SDL_UpdateTexture(texture.get(), nullptr, screen.frame_rgba().data(), kWidth * 4U))) {
                texture.reset();
            }
            return texture;
        };
        auto texture = new_screen(bus);
        auto linked_texture = linked ? new_screen(linked->bus) : Texture(nullptr, SDL_DestroyTexture);
        if (!texture || (linked && !linked_texture)) {
            std::cerr << "Could not initialize frame textures: " << SDL_GetError() << '\n';
            return 1;
        }

        std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> gamepad(
            nullptr, SDL_CloseGamepad
        );
        SDL_JoystickID gamepad_id = 0;
        std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> linked_pad(nullptr, SDL_CloseGamepad);
        SDL_JoystickID linked_pad_id = 0;
        const auto open_gamepads = [&] {
            open_first_gamepad(gamepad, gamepad_id, linked_pad_id);
            if (linked) open_first_gamepad(linked_pad, linked_pad_id, gamepad_id);
        };
        open_gamepads();

        InputState input;
        bool running = true;
        bool runtime_error = false;
        auto previous_time = std::chrono::steady_clock::now();
        auto next_autosave = previous_time + std::chrono::seconds(5);
#ifdef STEAMGB_HAS_STEAMWORKS
        auto next_steam_checkpoint = previous_time;
        const std::function<void()> settings_idle = [&] {
            if (steam_achievements) steam_achievements->poll();
        };
#else
        const std::function<void()> settings_idle;
#endif
        auto next_rumble_update = previous_time;
        bool gamepad_rumbling = false;
        bool autosave_failed = false;
        long double cycle_budget = 0.0L;
        std::string achievement_notice;
        auto notice_expires = previous_time;
        const auto flush_saves = [&](bool recovering = false) {
            error.clear();
            const bool primary_saved = save.flush(error);
            std::string peer_error;
            const bool peer_saved = !linked || linked->save.flush(peer_error);
            const auto recover = [&](const steamgb::BatterySave& source) {
                std::string recovery_error;
                const auto copy = source.preserve_unsaved(recovery_error);
                if (!copy.empty()) std::cerr << "Unsaved cartridge data preserved at " << copy << '\n';
                if (!recovery_error.empty()) std::cerr << "Recovery failed: " << recovery_error << '\n';
            };
            if (recovering && !primary_saved) recover(save);
            if (recovering && !peer_saved) recover(linked->save);
            if (!peer_saved) {
                if (!error.empty()) error += '\n';
                error += "Player two: " + peer_error;
            }
            return primary_saved && peer_saved;
        };
        const auto edit_settings = [&] {
            if (gamepad && gamepad_rumbling) SDL_RumbleGamepad(gamepad.get(), 0, 0, 0);
            if (audio_stream) SDL_ClearAudioStream(audio_stream.get());
            const bool fullscreen_before = settings.fullscreen;
            running = steamgb::frontend::show_settings(
                window.get(), renderer.get(), settings, settings_file, settings_idle);
            if (running && fullscreen_before != settings.fullscreen) {
                SDL_SetWindowFullscreen(window.get(), settings.fullscreen);
            }
            if (audio_stream) SDL_SetAudioStreamGain(audio_stream.get(), settings.volume / 100.0F);
            if (gamepad && !SDL_GamepadConnected(gamepad.get())) gamepad.reset();
            if (linked_pad && !SDL_GamepadConnected(linked_pad.get())) {
                linked_pad.reset();
                linked_pad_id = 0;
            }
            open_gamepads();
            gamepad_rumbling = false;
            input = {};
            input.apply(bus);
            previous_time = std::chrono::steady_clock::now();
            cycle_budget = 0;
            if (linked) {
                linked->input = {};
                linked->input.apply(linked->bus);
                linked->budget = 0;
            }
            if (running) {
                try {
                    render_frame(renderer.get(), texture.get(), linked_texture.get(),
                                 settings.integer_scale, achievement_notice);
                } catch (const std::exception& exception) {
                    std::cerr << "Could not restore the game display: " << exception.what() << '\n';
                    runtime_error = true;
                    running = false;
                }
            }
        };

        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                case SDL_EVENT_QUIT:
                    running = false;
                    break;
                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP:
                    if (event.key.key == SDLK_F1 && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                        edit_settings();
                    } else {
                        update_control(settings.keys, input.keyboard, event.key.key, event.type == SDL_EVENT_KEY_DOWN);
                        input.apply(bus);
                        if (linked && std::find(settings.keys.begin(), settings.keys.end(), event.key.key) == settings.keys.end()) {
                            update_control(kLinkKeys, linked->input.keyboard, event.key.key, event.type == SDL_EVENT_KEY_DOWN);
                            linked->input.apply(linked->bus);
                        }
                    }
                    break;
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    input.keyboard.fill(false);
                    input.apply(bus);
                    if (linked) {
                        linked->input.keyboard.fill(false);
                        linked->input.apply(linked->bus);
                    }
                    break;
                case SDL_EVENT_GAMEPAD_ADDED:
                    open_gamepads();
                    break;
                case SDL_EVENT_GAMEPAD_REMOVED:
                    if (gamepad && event.gdevice.which == gamepad_id) {
                        gamepad.reset();
                        gamepad_id = 0;
                        gamepad_rumbling = false;
                        clear_gamepad(input);
                        input.apply(bus);
                        open_gamepads();
                    } else if (linked_pad && event.gdevice.which == linked_pad_id) {
                        linked_pad.reset();
                        linked_pad_id = 0;
                        clear_gamepad(linked->input);
                        linked->input.apply(linked->bus);
                        open_gamepads();
                    }
                    break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                case SDL_EVENT_GAMEPAD_BUTTON_UP:
                    if (gamepad && event.gbutton.which == gamepad_id) {
                        const auto button = static_cast<SDL_GamepadButton>(event.gbutton.button);
                        const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                        const bool unmapped_stick = button == SDL_GAMEPAD_BUTTON_RIGHT_STICK &&
                            std::find(settings.buttons.begin(), settings.buttons.end(), button) == settings.buttons.end();
                        if (down && (button == SDL_GAMEPAD_BUTTON_GUIDE || unmapped_stick)) {
                            edit_settings();
                        } else {
                            update_control(settings.buttons, input.gamepad, button, down);
                            input.apply(bus);
                        }
                    } else if (linked_pad && event.gbutton.which == linked_pad_id) {
                        update_control(settings.buttons, linked->input.gamepad,
                            static_cast<SDL_GamepadButton>(event.gbutton.button), event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
                        linked->input.apply(linked->bus);
                    }
                    break;
                default:
                    break;
                }
            }
            if (!running) {
                break;
            }

            const auto now = std::chrono::steady_clock::now();
            if (header.mapper == steamgb::MapperType::mbc7) {
                constexpr int neutral = 0x81D0;
                constexpr int one_g = 0x70;
                const auto tilt = [&](SDL_GamepadAxis axis) {
                    const int stick = gamepad ? SDL_GetGamepadAxis(gamepad.get(), axis) : 0;
                    return static_cast<std::uint16_t>(neutral - stick * one_g / 32768);
                };
                cartridge.set_accelerometer(tilt(SDL_GAMEPAD_AXIS_RIGHTX), tilt(SDL_GAMEPAD_AXIS_RIGHTY));
            }
            const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
                now - previous_time
            );
            previous_time = now;
            const auto elapsed_cycles = static_cast<long double>(elapsed.count()) *
                                        kDmgClockHz / 1'000'000'000.0L;
            cycle_budget += elapsed_cycles;
            if (linked) linked->budget += elapsed_cycles;

            while (cycle_budget >= 4.0L || (linked && linked->budget >= 4.0L)) {
                // Run the lagging console first. Link edges are exchanged at
                // serial-port timing; the CPUs interleave at instruction boundaries.
                const bool run_linked = linked && linked->budget > cycle_budget;
                auto& active_bus = run_linked ? linked->bus : bus;
                const bool double_speed = active_bus.double_speed();
                const auto cycles = (run_linked ? linked->cpu : cpu).step(active_bus);
                if (cycles == 0) {
                    std::cerr << "CPU returned zero cycles; stopping runtime.\n";
                    runtime_error = true;
                    running = false;
                    break;
                }
                (run_linked ? linked->budget : cycle_budget) -=
                    static_cast<long double>(cycles) / (double_speed ? 2 : 1);
            }

            push_audio_samples(bus, audio_stream);
            (void)bus.take_serial_output();
            if (linked) {
                // The two screens share one audio device; play player one's audio.
                (void)linked->bus.take_audio_samples();
                (void)linked->bus.take_serial_output();
            }

            const bool rumble = cartridge.rumble_active();
            if (gamepad && (rumble != gamepad_rumbling || (rumble && now >= next_rumble_update))) {
                const std::uint16_t motor = rumble ? 0x8000 : 0;
                (void)SDL_RumbleGamepad(gamepad.get(), motor, motor, rumble ? 150 : 0);
                gamepad_rumbling = rumble;
                next_rumble_update = now + std::chrono::milliseconds(100);
            }

#ifdef STEAMGB_HAS_STEAMWORKS
            if (steam_achievements && now >= next_steam_checkpoint) {
                if (settings.achievements) steam_achievements->checkpoint();
                else steam_achievements->poll();
                next_steam_checkpoint = now + std::chrono::seconds(1);
            }
#endif
            if (now >= next_autosave) {
                next_autosave = now + std::chrono::seconds(5);
                if (!flush_saves()) {
                    if (!autosave_failed) std::cerr << "Autosave failed: " << error << '\n';
                    autosave_failed = true;
                } else {
                    autosave_failed = false;
                }
            }

            if (!running) {
                break;
            }

            const bool primary_frame = bus.consume_frame_ready();
            const bool linked_frame = linked && linked->bus.consume_frame_ready();
            if (primary_frame || linked_frame) {
                if (primary_frame && settings.achievements && !rules.empty()) {
                    std::string tracking_error;
                    const auto read = [&](std::uint16_t address) { return bus.peek8(address); };
#ifdef STEAMGB_HAS_STEAMWORKS
                    if (steam_achievements) steam_achievements->sample(read);
#endif
                    const auto earned = local_achievements.sample(read, tracking_error);
                    if (!tracking_error.empty()) std::cerr << "Warning: " << tracking_error << '\n';
                    for (const auto& id : earned) std::cout << "Achievement: " << id << '\n';
                    if (!earned.empty()) {
                        achievement_notice = "Achievement: " + earned.back();
                        if (earned.size() > 1) achievement_notice += " (+" + std::to_string(earned.size() - 1) + ")";
                        notice_expires = now + std::chrono::seconds(3);
                    }
                }
                if (!settings.achievements || now >= notice_expires) achievement_notice.clear();
                try {
                    const auto upload = [](SDL_Texture* screen, std::span<const std::uint8_t> pixels) {
                        if (pixels.size() != kRgbaBytes) {
                            throw std::runtime_error("PPU returned an invalid RGBA frame size.");
                        }
                        if (!SDL_UpdateTexture(screen, nullptr, pixels.data(), kWidth * 4U)) {
                            throw std::runtime_error(SDL_GetError());
                        }
                    };
                    if (primary_frame) upload(texture.get(), bus.frame_rgba());
                    if (linked_frame) upload(linked_texture.get(), linked->bus.frame_rgba());
                    render_frame(renderer.get(), texture.get(), linked_texture.get(),
                                 settings.integer_scale, achievement_notice);
                } catch (const std::exception& exception) {
                    std::cerr << "Could not render PPU frame: " << exception.what() << '\n';
                    runtime_error = true;
                    break;
                }
            } else if (cycle_budget < 256.0L) {
                SDL_Delay(1);
            }
        }

        if (!flush_saves(true)) {
            std::cerr << "Unable to save cartridge data: " << error << '\n';
            return 1;
        }
#ifdef STEAMGB_HAS_STEAMWORKS
        if (settings.achievements && steam_achievements) steam_achievements->checkpoint();
#endif
        if (runtime_error) {
            return 1;
        }
        return 0;
    }();

    return result;
}
