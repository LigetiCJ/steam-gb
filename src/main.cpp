#include "steamgb/battery_save.hpp"
#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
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
    const bool import = argc == 4 || argc == 5;
    const bool replace_save = argc == 5 && std::string_view(argv[4]) == "--replace-save";
    if (argc != 2 && (!import || std::string_view(argv[2]) != "--import-save" ||
                      (argc == 5 && !replace_save))) {
        std::cerr << "Usage: steam-gb <game.gb|game.gbc> "
                     "[--import-save <raw.sav> [--replace-save]]\n";
        return 2;
    }

    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(argv[1], cartridge, error)) {
        std::cerr << "Unable to load cartridge: " << error << '\n';
        return 1;
    }

    const auto& header = cartridge.header();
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
            std::cerr << "Could not resolve the save directory: " << SDL_GetError() << '\n';
            return 1;
        }
        const std::string_view utf8(preference_path.get());
        const auto save_root =
            std::filesystem::path(std::u8string(utf8.begin(), utf8.end())) / "saves";
        if (!save.open(save_root, error)) {
            std::cerr << "Unable to load battery save: " << error << '\n';
            return 1;
        }
        std::cout << "Battery save: " << save.path() << '\n';
    }
    if (import) {
        std::cout << "Importing raw cartridge RAM for " << header.title
                  << " (no RTC data in this format)\n";
        if (!save.import_ram(argv[3], replace_save, error)) {
            std::cerr << "Unable to import save: " << error << '\n';
            return 1;
        }
    }

    const bool color = (header.cgb_flag & 0x80U) != 0;
    steamgb::MemoryBus bus(cartridge, color ? steamgb::Model::cgb : steamgb::Model::dmg);
    steamgb::Cpu cpu;
    if (color) cpu.reset_cgb();
    else cpu.reset_dmg();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::cerr << "SDL initialization failed: " << SDL_GetError() << '\n';
        SDL_Quit();
        return 1;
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

    SDL_Quit();
    return result;
}
