// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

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
    const auto usage = [] {
        std::cerr << "Usage: steamgb-render-rom-frame <rom.gb|rom.gbc> "
                     "<frame-count|breakpoint> <output.ppm> "
                     "[--model dmg|cgb] [--cgb-revision cgb0|cgbABCDE|cgbD]\n";
        return 2;
    };
    if (argc < 4 || argc > 8 || (argc % 2) != 0) return usage();
    auto model = steamgb::Model::dmg;
    auto revision = steamgb::CgbRevision::cgb_abcde;
    bool model_selected = false;
    bool revision_selected = false;
    for (int i = 4; i < argc; i += 2) {
        const std::string_view option(argv[i]);
        const std::string_view value(argv[i + 1]);
        if (option == "--model" && !model_selected) {
            if (value == "dmg") model = steamgb::Model::dmg;
            else if (value == "cgb") model = steamgb::Model::cgb;
            else return usage();
            model_selected = true;
        } else if (option == "--cgb-revision" && !revision_selected) {
            if (value == "cgb0") revision = steamgb::CgbRevision::cgb0;
            else if (value == "cgbABCDE") revision = steamgb::CgbRevision::cgb_abcde;
            else if (value == "cgbD") revision = steamgb::CgbRevision::cgb_d;
            else return usage();
            revision_selected = true;
        } else {
            return usage();
        }
    }
    if (revision_selected && model != steamgb::Model::cgb) return usage();

    std::uint32_t requested_frames = 0;
    const bool capture_breakpoint = std::string_view(argv[2]) == "breakpoint";
    if (!capture_breakpoint && !parse_frame_count(argv[2], requested_frames)) {
        std::cerr << "Use a frame count from 1 to 1000 or 'breakpoint'.\n";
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

    const bool compatibility = model == steamgb::Model::cgb &&
                               (cartridge.header().cgb_flag & 0x80U) == 0;
    steamgb::MemoryBus bus(cartridge, model, compatibility, revision);
    steamgb::Cpu cpu;
    if (compatibility) cpu.reset_cgb_compatibility(cartridge.cgb_compatibility_title_checksum());
    else if (model == steamgb::Model::cgb) cpu.reset_cgb();
    else cpu.reset_dmg();
    std::uint32_t completed_frames = 0;
    std::uint64_t instruction_limit = capture_breakpoint ? 10'000'000U
        : static_cast<std::uint64_t>(requested_frames) * 1'000'000U;

    bool reached_breakpoint = false;
    while (instruction_limit-- != 0 &&
           (capture_breakpoint || completed_frames < requested_frames)) {
        if (capture_breakpoint && !cpu.halted() && !cpu.locked() &&
            !cpu.stopped() && bus.peek8(cpu.registers().pc) == 0x40U) {
            reached_breakpoint = true;
            break;
        }
        (void)cpu.step(bus);
        if (bus.consume_frame_ready()) {
            ++completed_frames;
        }
    }

    if (capture_breakpoint && !reached_breakpoint) {
        std::cerr << "ROM did not reach LD B,B within the instruction limit.\n";
        return 1;
    }
    if (!capture_breakpoint && completed_frames != requested_frames) {
        std::cerr << "ROM did not produce " << requested_frames
                  << " completed frame(s) within the instruction limit.\n";
        return 1;
    }
    if (!write_ppm(argv[3], bus.frame_rgba())) {
        return 1;
    }
    std::cout << "Wrote " << argv[3] << " after " << completed_frames
              << " completed frame(s)\n";
    return 0;
}
