// SPDX-License-Identifier: Apache-2.0

#include "steamgb/battery_save.hpp"
#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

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
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using Button = steamgb::MemoryBus::JoypadButton;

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

std::filesystem::path utf8_path(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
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

std::filesystem::path startup_rom() {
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

struct InputState {
    std::array<bool, kButtons.size()> keyboard{};
    std::array<bool, kButtons.size()> gamepad{};

    void apply(steamgb::MemoryBus& bus) const noexcept {
        for (std::size_t i = 0; i < kButtons.size(); ++i) {
            bus.set_joypad_button(kButtons[i], keyboard[i] || gamepad[i]);
        }
    }
};

std::optional<std::size_t> keyboard_button(SDL_Keycode key) noexcept {
    switch (key) {
    case SDLK_RIGHT: return 0;
    case SDLK_LEFT: return 1;
    case SDLK_UP: return 2;
    case SDLK_DOWN: return 3;
    case SDLK_Z: return 4;
    case SDLK_X: return 5;
    case SDLK_BACKSPACE: return 6;
    case SDLK_RETURN: return 7;
    default: return std::nullopt;
    }
}

std::optional<std::size_t> gamepad_button(SDL_GamepadButton button) noexcept {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 0;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 1;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return 2;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 3;
    case SDL_GAMEPAD_BUTTON_SOUTH: return 4;
    case SDL_GAMEPAD_BUTTON_EAST: return 5;
    case SDL_GAMEPAD_BUTTON_BACK: return 6;
    case SDL_GAMEPAD_BUTTON_START: return 7;
    default: return std::nullopt;
    }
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
    SDL_JoystickID& gamepad_id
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
        gamepad.reset(SDL_OpenGamepad(devices[i]));
        if (gamepad) {
            gamepad_id = SDL_GetGamepadID(gamepad.get());
        }
    }
    SDL_free(devices);
}

void render_frame(SDL_Renderer* renderer, SDL_Texture* texture) {
    int output_width = 0;
    int output_height = 0;
    if (!SDL_GetRenderOutputSize(renderer, &output_width, &output_height)) {
        throw std::runtime_error(SDL_GetError());
    }
    if (output_width <= 0 || output_height <= 0) {
        return;
    }

    const float scale = std::min(
        static_cast<float>(output_width) / static_cast<float>(kWidth),
        static_cast<float>(output_height) / static_cast<float>(kHeight)
    );
    const float draw_width = static_cast<float>(kWidth) * scale;
    const float draw_height = static_cast<float>(kHeight) * scale;
    const SDL_FRect destination{
        (static_cast<float>(output_width) - draw_width) / 2.0F,
        (static_cast<float>(output_height) - draw_height) / 2.0F,
        draw_width,
        draw_height,
    };

    if (!SDL_SetRenderDrawColor(renderer, 16, 18, 22, 255) ||
        !SDL_RenderClear(renderer) ||
        !SDL_RenderTexture(renderer, texture, nullptr, &destination) ||
        !SDL_RenderPresent(renderer)) {
        throw std::runtime_error(SDL_GetError());
    }
}

} // namespace

int main(int argc, char** argv) {
    const char* import_path = nullptr;
    bool replace_save = false;
    std::optional<steamgb::Model> requested_model;
    auto mapper = steamgb::MapperOverride::automatic;
    const auto usage = [] {
        std::cout << "Without arguments, Steam GB opens the ROM in steamapp.ini, the first\n"
                     "nearby .gb or .gbc file, or a file picker if neither exists.\n"
                     "Usage: steam-gb <game.gb|game.gbc> "
                     "[--model dmg|cgb] [--mapper mbc30|m161|wisdom-tree] "
                     "[--import-save <raw.sav> [--replace-save]]\n"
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
    for (int i = 2; i < argc; ++i) {
        const std::string_view option(argv[i]);
        if (option == "--replace-save" && !replace_save) {
            replace_save = true;
            continue;
        }
        if (++i >= argc) return invalid_arguments();
        const std::string_view value(argv[i]);
        if (option == "--import-save" && !import_path) {
            import_path = argv[i];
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

    struct SdlLifetime {
        ~SdlLifetime() { SDL_Quit(); }
    };
    const SdlLifetime sdl;
    SDL_SetAppMetadata("Steam GB", STEAMGB_VERSION, "com.steamgb.player");
    std::string error;
    const bool automatic_launch = argc < 2;
    const auto report_launch_error = [&](const char* title, const std::string& message) {
        std::cerr << title << ": " << message << '\n';
        if (automatic_launch) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message.c_str(), nullptr);
        return 1;
    };
    std::filesystem::path rom_path;
    bool picker_opened = false;
    if (automatic_launch) {
        try {
            rom_path = startup_rom();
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

    steamgb::BatterySave save(cartridge);
    if (header.battery_backed && (header.ram_size != 0 || header.rtc_backed)) {
        const std::unique_ptr<char, decltype(&SDL_free)> preference_path(
            SDL_GetPrefPath("SteamGB", "SteamGB"), SDL_free);
        if (!preference_path) {
            return report_launch_error("Could not resolve the save directory", SDL_GetError());
        }
        const auto save_root = utf8_path(preference_path.get()) / "saves";
        if (!save.open(save_root, error)) {
            return report_launch_error("Unable to load battery save", error);
        }
        std::cout << "Battery save: " << save.path() << '\n';
    }
    if (import_path) {
        std::cout << "Importing raw cartridge RAM for " << header.title
                  << " (no RTC data in this format)\n";
        if (!save.import_ram(utf8_path(import_path), replace_save, error)) {
            std::cerr << "Unable to import save: " << error << '\n';
            return 1;
        }
    }

    const bool compatibility = model == steamgb::Model::cgb && !color_capable;
    steamgb::MemoryBus bus(cartridge, model, compatibility);
    steamgb::Cpu cpu;
    if (compatibility) cpu.reset_cgb_compatibility(cartridge.cgb_compatibility_title_checksum());
    else if (model == steamgb::Model::cgb) cpu.reset_cgb();
    else cpu.reset_dmg();

    if (!SDL_Init(SDL_INIT_GAMEPAD | (picker_opened ? 0 : SDL_INIT_VIDEO))) {
        return report_launch_error("SDL initialization failed", SDL_GetError());
    }

    const int result = [&]() -> int {
        // Keep the stream scoped inside the runtime so it is destroyed before SDL_Quit().
        AudioStream audio_stream = open_audio_stream();

        const std::string title = "Steam GB — " + header.title;
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow(title.c_str(), 640, 576, SDL_WINDOW_RESIZABLE),
            SDL_DestroyWindow
        );
        if (!window) {
            std::cerr << "Could not create application window: " << SDL_GetError() << '\n';
            return 1;
        }

        std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
            SDL_CreateRenderer(window.get(), nullptr),
            SDL_DestroyRenderer
        );
        if (!renderer) {
            std::cerr << "Could not create application renderer: " << SDL_GetError() << '\n';
            return 1;
        }

        std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(
            SDL_CreateTexture(
                renderer.get(),
                SDL_PIXELFORMAT_RGBA32,
                SDL_TEXTUREACCESS_STREAMING,
                static_cast<int>(kWidth),
                static_cast<int>(kHeight)
            ),
            SDL_DestroyTexture
        );
        if (!texture) {
            std::cerr << "Could not create frame texture: " << SDL_GetError() << '\n';
            return 1;
        }

        std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> gamepad(
            nullptr, SDL_CloseGamepad
        );
        SDL_JoystickID gamepad_id = 0;
        open_first_gamepad(gamepad, gamepad_id);

        InputState input;
        bool running = true;
        bool runtime_error = false;
        auto previous_time = std::chrono::steady_clock::now();
        auto next_autosave = previous_time + std::chrono::seconds(5);
        auto next_rumble_update = previous_time;
        bool gamepad_rumbling = false;
        bool autosave_failed = false;
        long double cycle_budget = 0.0L;

        while (running) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                case SDL_EVENT_QUIT:
                    running = false;
                    break;
                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP: {
                    if (const auto index = keyboard_button(event.key.key)) {
                        input.keyboard[*index] = event.type == SDL_EVENT_KEY_DOWN;
                        input.apply(bus);
                    }
                    break;
                }
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    input.keyboard.fill(false);
                    input.apply(bus);
                    break;
                case SDL_EVENT_GAMEPAD_ADDED:
                    open_first_gamepad(gamepad, gamepad_id);
                    break;
                case SDL_EVENT_GAMEPAD_REMOVED:
                    if (gamepad && event.gdevice.which == gamepad_id) {
                        gamepad.reset();
                        gamepad_id = 0;
                        gamepad_rumbling = false;
                        clear_gamepad(input);
                        input.apply(bus);
                        open_first_gamepad(gamepad, gamepad_id);
                    }
                    break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                case SDL_EVENT_GAMEPAD_BUTTON_UP:
                    if (gamepad && event.gbutton.which == gamepad_id) {
                        if (const auto index = gamepad_button(
                                static_cast<SDL_GamepadButton>(event.gbutton.button)
                            )) {
                            input.gamepad[*index] =
                                event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                            input.apply(bus);
                        }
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
            cycle_budget += static_cast<long double>(elapsed.count()) *
                kDmgClockHz / 1'000'000'000.0L;

            while (cycle_budget >= 4.0L) {
                const bool double_speed = bus.double_speed();
                const std::uint32_t cycles = cpu.step(bus);
                if (cycles == 0) {
                    std::cerr << "CPU returned zero cycles; stopping runtime.\n";
                    runtime_error = true;
                    running = false;
                    break;
                }
                cycle_budget -= static_cast<long double>(cycles) / (double_speed ? 2 : 1);
            }

            push_audio_samples(bus, audio_stream);

            const bool rumble = cartridge.rumble_active();
            if (gamepad && (rumble != gamepad_rumbling || (rumble && now >= next_rumble_update))) {
                const std::uint16_t motor = rumble ? 0x8000 : 0;
                (void)SDL_RumbleGamepad(gamepad.get(), motor, motor, rumble ? 150 : 0);
                gamepad_rumbling = rumble;
                next_rumble_update = now + std::chrono::milliseconds(100);
            }

            if (now >= next_autosave) {
                next_autosave = now + std::chrono::seconds(5);
                if (!save.flush(error)) {
                    if (!autosave_failed) std::cerr << "Autosave failed: " << error << '\n';
                    autosave_failed = true;
                } else {
                    autosave_failed = false;
                }
            }

            if (!running) {
                break;
            }

            if (bus.consume_frame_ready()) {
                const auto pixels = bus.frame_rgba();
                if (pixels.size() != kRgbaBytes) {
                    std::cerr << "PPU returned an invalid RGBA frame size (expected "
                              << kRgbaBytes << " bytes, received " << pixels.size()
                              << ").\n";
                    runtime_error = true;
                    break;
                }
                if (!SDL_UpdateTexture(
                        texture.get(), nullptr, pixels.data(),
                        static_cast<int>(kWidth * 4)
                    )) {
                    std::cerr << "Could not upload PPU frame: " << SDL_GetError() << '\n';
                    runtime_error = true;
                    break;
                }
                try {
                    render_frame(renderer.get(), texture.get());
                } catch (const std::exception& exception) {
                    std::cerr << "Could not render PPU frame: " << exception.what() << '\n';
                    runtime_error = true;
                    break;
                }
            } else if (cycle_budget < 256.0L) {
                SDL_Delay(1);
            }
        }

        if (!save.flush(error)) {
            std::cerr << "Unable to save cartridge data: " << error << '\n';
            return 1;
        }
        if (runtime_error) {
            return 1;
        }
        return 0;
    }();

    return result;
}
