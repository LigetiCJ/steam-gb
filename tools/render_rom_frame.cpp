#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

bool parse_frame_count(const char* text, std::uint32_t& frame_count) {
    const std::string input(text);
    const auto [end, error] =
        std::from_chars(input.data(), input.data() + input.size(), frame_count);
    return error == std::errc{} && end == input.data() + input.size() &&
           frame_count > 0 && frame_count <= 1000;
}

bool write_ppm(
    const std::filesystem::path& path,
    std::span<const std::uint8_t> rgba
) {
    constexpr std::size_t width = 160;
    constexpr std::size_t height = 144;
    constexpr std::size_t expected_bytes = width * height * 4;
    if (rgba.size() != expected_bytes) {
        std::cerr << "Unexpected frame size: " << rgba.size() << " bytes\n";
        return false;
    }

    std::ofstream output(path, std::ios::binary);
    if (!output) {
        std::cerr << "Could not create output image: " << path.string() << '\n';
        return false;
    }
    output << "P6\n" << width << ' ' << height << "\n255\n";
    for (std::size_t pixel = 0; pixel < width * height; ++pixel) {
        const auto offset = pixel * 4U;
        output.put(static_cast<char>(rgba[offset]));
        output.put(static_cast<char>(rgba[offset + 1U]));
        output.put(static_cast<char>(rgba[offset + 2U]));
    }
    return output.good();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4 && argc != 6) {
        std::cerr << "Usage: steamgb-render-rom-frame <rom.gb|rom.gbc> "
                     "<frame-count> <output.ppm> [--model dmg|cgb]\n";
        return 2;
    }
    auto model = steamgb::Model::dmg;
    if (argc == 6) {
        const std::string model_option(argv[4]);
        const std::string model_name(argv[5]);
        if (model_option != "--model" ||
            (model_name != "dmg" && model_name != "cgb")) {
            std::cerr << "Model must be selected as --model dmg|cgb.\n";
            return 2;
        }
        model = model_name == "cgb" ? steamgb::Model::cgb : steamgb::Model::dmg;
    }

    std::uint32_t requested_frames = 0;
    if (!parse_frame_count(argv[2], requested_frames)) {
        std::cerr << "Frame count must be an integer from 1 to 1000.\n";
        return 2;
    }

    steamgb::Cartridge cartridge;
    std::string error;
    if (!steamgb::Cartridge::load(argv[1], cartridge, error)) {
        std::cerr << "Unable to load ROM: " << error << '\n';
        return 1;
    }
    if (model == steamgb::Model::dmg &&
        (cartridge.header().cgb_flag & 0xC0U) == 0xC0U) {
        std::cerr << "UNSUPPORTED: CGB-only ROM; select --model cgb.\n";
        return 4;
    }

    steamgb::MemoryBus bus(cartridge, model);
    steamgb::Cpu cpu;
    if (model == steamgb::Model::cgb) cpu.reset_cgb();
    else cpu.reset_dmg();
    std::uint32_t completed_frames = 0;
    std::uint64_t instruction_limit =
        static_cast<std::uint64_t>(requested_frames) * 1'000'000U;

    while (completed_frames < requested_frames && instruction_limit-- != 0) {
        (void)cpu.step(bus);
        if (bus.consume_frame_ready()) {
            ++completed_frames;
        }
    }

    if (completed_frames != requested_frames) {
        std::cerr << "ROM did not produce " << requested_frames
                  << " completed frame(s) within the instruction limit.\n";
        return 1;
    }
    if (!write_ppm(argv[3], bus.frame_rgba())) {
        return 1;
    }
    std::cout << "Wrote " << requested_frames << " frame(s) to "
              << argv[3] << '\n';
    return 0;
}
