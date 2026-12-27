#include "steamgb/cartridge.hpp"

#include <fstream>
#include <utility>

namespace steamgb {
namespace {

constexpr std::size_t kRomBankSize = 0x4000;
constexpr std::size_t kRamBankSize = 0x2000;
constexpr std::size_t kHeaderMinimumSize = 0x150;
constexpr std::size_t kMaximumSupportedRomSize = 8U * 1024U * 1024U;
constexpr std::uint32_t kRtcCyclesPerSecond = 4'194'304;
constexpr std::array<std::uint8_t, 48> kNintendoLogo{
    0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B,
    0x03, 0x73, 0x00, 0x83, 0x00, 0x0C, 0x00, 0x0D,
    0x00, 0x08, 0x11, 0x1F, 0x88, 0x89, 0x00, 0x0E,
    0xDC, 0xCC, 0x6E, 0xE6, 0xDD, 0xDD, 0xD9, 0x99,
    0xBB, 0xBB, 0x67, 0x63, 0x6E, 0x0E, 0xEC, 0xCC,
    0xDD, 0xDC, 0x99, 0x9F, 0xBB, 0xB9, 0x33, 0x3E,
};
constexpr std::size_t kMbc1MulticartHeaderBank = 0x10;

std::size_t declared_rom_size(std::uint8_t code) {
    if (code <= 0x08) {
        return 32U * 1024U * (std::size_t{1} << code);
    }

    switch (code) {
    case 0x52:
        return 72U * kRomBankSize;
    case 0x53:
        return 80U * kRomBankSize;
    case 0x54:
        return 96U * kRomBankSize;
    default:
        return 0;
    }
}

std::size_t declared_ram_size(std::uint8_t code) {
    switch (code) {
    case 0x00:
        return 0;
    case 0x01:
        return 2U * 1024U; // Seen in homebrew despite being undocumented.
    case 0x02:
        return 8U * 1024U;
    case 0x03:
        return 32U * 1024U;
    case 0x04:
        return 128U * 1024U;
    case 0x05:
        return 64U * 1024U;
    default:
        return 0;
    }
}

bool parse_mapper(
    std::uint8_t code,
    MapperType& mapper,
    bool& battery,
    bool& rtc
) {
    rtc = false;
    switch (code) {
    case 0x00:
        mapper = MapperType::rom_only;
        battery = false;
        return true;
    case 0x08:
        mapper = MapperType::rom_only;
        battery = false;
        return true;
    case 0x09:
        mapper = MapperType::rom_only;
        battery = true;
        return true;
    case 0x01:
    case 0x02:
        mapper = MapperType::mbc1;
        battery = false;
        return true;
    case 0x03:
        mapper = MapperType::mbc1;
        battery = true;
        return true;
    case 0x05:
        mapper = MapperType::mbc2;
        battery = false;
        return true;
    case 0x06:
        mapper = MapperType::mbc2;
        battery = true;
        return true;
    case 0x0F:
        mapper = MapperType::mbc3;
        battery = true;
        rtc = true;
        return true;
    case 0x10:
        mapper = MapperType::mbc3;
        battery = true;
        rtc = true;
        return true;
    case 0x11:
    case 0x12:
        mapper = MapperType::mbc3;
        battery = false;
        return true;
    case 0x13:
        mapper = MapperType::mbc3;
        battery = true;
        return true;
    case 0x19:
        mapper = MapperType::mbc5;
        battery = false;
        return true;
    case 0x1A:
        mapper = MapperType::mbc5;
        battery = false;
        return true;
    case 0x1B:
        mapper = MapperType::mbc5;
        battery = true;
        return true;
    case 0x1C:
        mapper = MapperType::mbc5;
        battery = false;
        return true;
    case 0x1D:
        mapper = MapperType::mbc5;
        battery = false;
        return true;
    case 0x1E:
        mapper = MapperType::mbc5;
        battery = true;
        return true;
    default:
        return false;
    }
}

std::string read_title(const std::vector<std::uint8_t>& rom, std::uint8_t cgb_flag) {
    const std::size_t title_end = (cgb_flag & 0x80U) != 0 ? 0x143U : 0x144U;
    std::string title;
    for (std::size_t i = 0x134; i < title_end; ++i) {
        const auto character = rom[i];
        if (character == 0) {
            break;
        }
        if (character >= 0x20 && character <= 0x7E) {
            title.push_back(static_cast<char>(character));
        } else {
            title.push_back('?');
        }
    }
    return title.empty() ? "Untitled Game" : title;
}

bool verify_header_checksum(const std::vector<std::uint8_t>& rom) {
    std::uint8_t checksum = 0;
    for (std::size_t address = 0x134; address <= 0x14C; ++address) {
        checksum = static_cast<std::uint8_t>(
            checksum - rom[address] - 1U
        );
    }
    return checksum == rom[0x14D];
}

bool has_mbc1_multicart_header(const std::vector<std::uint8_t>& rom) {
    const auto header_offset =
        kMbc1MulticartHeaderBank * kRomBankSize;
    constexpr std::size_t logo_address = 0x0104;
    constexpr std::size_t checksum_address = 0x014D;
    if (rom.size() < header_offset + checksum_address + 1U) {
        return false;
    }
    for (std::size_t i = 0; i < kNintendoLogo.size(); ++i) {
        if (rom[header_offset + logo_address + i] != kNintendoLogo[i]) {
            return false;
        }
    }

    std::uint8_t checksum = 0;
    for (std::size_t address = 0x0134; address <= 0x014C; ++address) {
        checksum = static_cast<std::uint8_t>(
            checksum - rom[header_offset + address] - 1U
        );
    }
    return checksum == rom[header_offset + checksum_address];
}

} // namespace

bool Cartridge::load(
    const std::filesystem::path& path,
    Cartridge& result,
    std::string& error
) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Could not open ROM file: " + path.string();
        return false;
    }

    input.seekg(0, std::ios::end);
    const auto file_size = input.tellg();
    if (file_size < 0) {
        error = "Could not determine ROM file size";
        return false;
    }
    if (static_cast<std::uintmax_t>(file_size) > kMaximumSupportedRomSize) {
        error = "ROM file exceeds the current 8 MiB size limit";
        return false;
    }
    input.seekg(0, std::ios::beg);

    std::vector<std::uint8_t> rom(static_cast<std::size_t>(file_size));
    input.read(
        reinterpret_cast<char*>(rom.data()),
        static_cast<std::streamsize>(rom.size())
    );
    if (!input && !rom.empty()) {
        error = "Could not read the complete ROM file";
        return false;
    }

    if (rom.size() < kHeaderMinimumSize) {
        error = "ROM is too small to contain a complete Game Boy cartridge header";
        return false;
    }

    const auto rom_size_code = rom[0x148];
    const auto expected_rom_size = declared_rom_size(rom_size_code);
    if (expected_rom_size == 0) {
        error = "ROM uses an unsupported or invalid ROM-size code";
        return false;
    }
    if (rom.size() < expected_rom_size) {
        error = "ROM file is shorter than the size declared in its cartridge header";
        return false;
    }
    rom.resize(expected_rom_size);

    CartridgeHeader header;
    header.type_code = rom[0x147];
    header.rom_size_code = rom_size_code;
    header.ram_size_code = rom[0x149];
    header.cgb_flag = rom[0x143];
    header.declared_rom_size = expected_rom_size;
    header.ram_size = declared_ram_size(header.ram_size_code);
    header.title = read_title(rom, header.cgb_flag);
    header.header_checksum_valid = verify_header_checksum(rom);

    if (!parse_mapper(
            header.type_code,
            header.mapper,
            header.battery_backed,
            header.rtc_backed
        )) {
        error = "Unsupported cartridge mapper/type: 0x";
        constexpr char digits[] = "0123456789ABCDEF";
        error.push_back(digits[(header.type_code >> 4U) & 0x0FU]);
        error.push_back(digits[header.type_code & 0x0FU]);
        return false;
    }

    if (header.mapper == MapperType::mbc2) {
        header.ram_size = 512;
    }

    const bool cartridge_has_ram =
        header.type_code == 0x02 || header.type_code == 0x03 ||
        header.type_code == 0x08 || header.type_code == 0x09 ||
        header.type_code == 0x05 || header.type_code == 0x06 ||
        header.type_code == 0x10 || header.type_code == 0x12 ||
        header.type_code == 0x13 ||
        header.type_code == 0x1A || header.type_code == 0x1B ||
        header.type_code == 0x1D || header.type_code == 0x1E;
    if (!cartridge_has_ram) {
        header.ram_size = 0;
    }

    if (header.mapper == MapperType::rom_only && rom.size() > 2U * kRomBankSize) {
        error = "ROM-only cartridges cannot address more than 32 KiB";
        return false;
    }

    Cartridge loaded;
    loaded.header_ = std::move(header);
    loaded.rom_ = std::move(rom);
    loaded.ram_.resize(loaded.header_.ram_size, 0xFF);
    loaded.mbc1_multicart_ =
        loaded.header_.mapper == MapperType::mbc1 &&
        loaded.header_.declared_rom_size >= 1024U * 1024U &&
        has_mbc1_multicart_header(loaded.rom_);
    loaded.mbc5_rumble_variant_ =
        loaded.header_.type_code == 0x1C ||
        loaded.header_.type_code == 0x1D ||
        loaded.header_.type_code == 0x1E;
    result = std::move(loaded);
    error.clear();
    return true;
}

std::uint8_t Cartridge::cgb_compatibility_title_checksum() const noexcept {
    const auto old_licensee = read(0x014B);
    const bool nintendo = old_licensee == 0x01 ||
        (old_licensee == 0x33 && read(0x0144) == '0' && read(0x0145) == '1');
    std::uint8_t checksum = 0;
    if (nintendo) {
        for (std::uint16_t address = 0x0134; address <= 0x0143; ++address) {
            checksum = static_cast<std::uint8_t>(checksum + read(address));
        }
    }
    return checksum;
}

const CartridgeHeader& Cartridge::header() const noexcept {
    return header_;
}

std::uint8_t Cartridge::read(std::uint16_t address) const noexcept {
    if (address < 0x8000U) {
        const auto bank = selected_rom_bank(address);
        const auto offset = bank * kRomBankSize + (address % kRomBankSize);
        return offset < rom_.size() ? rom_[offset] : 0xFF;
    }

    if (address >= 0xA000U && address <= 0xBFFFU) {
        if (header_.mapper == MapperType::mbc3) {
            if (!ram_enabled_) {
                return 0xFF;
            }
            if (mbc3_ram_rtc_select_ >= 0x08U &&
                mbc3_ram_rtc_select_ <= 0x0CU) {
                if (!header_.rtc_backed) {
                    return 0xFF;
                }
                const auto& registers = mbc3_rtc_latch_valid_
                    ? mbc3_rtc_latched_
                    : mbc3_rtc_;
                const auto value =
                    registers[mbc3_ram_rtc_select_ - 0x08U];
                return mbc3_ram_rtc_select_ == 0x0CU
                    ? static_cast<std::uint8_t>(0x3EU | (value & 0xC1U))
                    : value;
            }
            if (mbc3_ram_rtc_select_ > 0x03U || ram_.empty()) {
                return 0xFF;
            }
        }
        if (ram_.empty() ||
            ((header_.mapper == MapperType::mbc1 ||
              header_.mapper == MapperType::mbc2 ||
              header_.mapper == MapperType::mbc3 ||
              header_.mapper == MapperType::mbc5) && !ram_enabled_)) {
            return 0xFF;
        }
        if (header_.mapper == MapperType::mbc2) {
            const auto value = ram_[(address - 0xA000U) & 0x01FFU];
            return static_cast<std::uint8_t>(0xF0U | (value & 0x0FU));
        }
        const auto offset =
            (selected_ram_bank() * kRamBankSize + (address - 0xA000U)) % ram_.size();
        return ram_[offset];
    }

    return 0xFF;
}

void Cartridge::write(std::uint16_t address, std::uint8_t value) noexcept {
    if (header_.mapper == MapperType::mbc3 && address < 0x8000U) {
        if (address < 0x2000U) {
            ram_enabled_ = (value & 0x0FU) == 0x0AU;
        } else if (address < 0x4000U) {
            mbc3_rom_bank_ = value & 0x7FU;
            if (mbc3_rom_bank_ == 0) {
                mbc3_rom_bank_ = 1;
            }
        } else if (address < 0x6000U) {
            mbc3_ram_rtc_select_ = value;
        } else {
            if (mbc3_latch_write_ == 0x00U && value == 0x01U &&
                header_.rtc_backed) {
                mbc3_rtc_latched_ = mbc3_rtc_;
                mbc3_rtc_latch_valid_ = true;
            }
            mbc3_latch_write_ = value;
        }
        return;
    }

    if (header_.mapper == MapperType::mbc1 && address < 0x8000U) {
        if (address < 0x2000U) {
            ram_enabled_ = (value & 0x0FU) == 0x0AU;
        } else if (address < 0x4000U) {
            mbc1_rom_low5_ = value & 0x1FU;
        } else if (address < 0x6000U) {
            mbc1_bank_high2_ = value & 0x03U;
        } else {
            mbc1_ram_mode_ = (value & 0x01U) != 0;
        }
        return;
    }

    if (header_.mapper == MapperType::mbc2 && address < 0x4000U) {
        if ((address & 0x0100U) == 0) {
            ram_enabled_ = (value & 0x0FU) == 0x0AU;
        } else {
            mbc2_rom_bank_ = value & 0x0FU;
            if (mbc2_rom_bank_ == 0) {
                mbc2_rom_bank_ = 1;
            }
        }
        return;
    }

    if (header_.mapper == MapperType::mbc5 && address < 0x8000U) {
        if (address < 0x2000U) {
            ram_enabled_ = (value & 0x0FU) == 0x0AU;
        } else if (address < 0x3000U) {
            mbc5_rom_bank_ = static_cast<std::uint16_t>(
                (mbc5_rom_bank_ & 0x0100U) | value
            );
        } else if (address < 0x4000U) {
            mbc5_rom_bank_ = static_cast<std::uint16_t>(
                (mbc5_rom_bank_ & 0x00FFU) | ((value & 0x01U) << 8U)
            );
        } else if (address < 0x6000U) {
            if (mbc5_rumble_variant_) {
                mbc5_ram_bank_ = value & 0x07U;
                rumble_active_ = (value & 0x08U) != 0;
            } else {
                mbc5_ram_bank_ = value & 0x0FU;
            }
        }
        return;
    }

    if (address >= 0xA000U && address <= 0xBFFFU) {
        if (header_.mapper == MapperType::mbc3) {
            if (!ram_enabled_) {
                return;
            }
            if (mbc3_ram_rtc_select_ >= 0x08U &&
                mbc3_ram_rtc_select_ <= 0x0CU) {
                if (!header_.rtc_backed) {
                    return;
                }
                auto& reg = mbc3_rtc_[mbc3_ram_rtc_select_ - 0x08U];
                switch (mbc3_ram_rtc_select_) {
                case 0x08:
                    reg = value % 60U;
                    break;
                case 0x09:
                    reg = value % 60U;
                    break;
                case 0x0A:
                    reg = value % 24U;
                    break;
                case 0x0B:
                    reg = value;
                    break;
                case 0x0C:
                    // Only day bit 8, halt, and sticky carry are writable.
                    reg = static_cast<std::uint8_t>(value & 0xC1U);
                    break;
                default:
                    break;
                }
                return;
            }
            if (mbc3_ram_rtc_select_ > 0x03U || ram_.empty()) {
                return;
            }
        }
        if (ram_.empty()) {
            return;
        }
        if ((header_.mapper == MapperType::mbc1 ||
             header_.mapper == MapperType::mbc2 ||
             header_.mapper == MapperType::mbc3 ||
             header_.mapper == MapperType::mbc5) && !ram_enabled_) {
            return;
        }
        if (header_.mapper == MapperType::mbc2) {
            ram_[(address - 0xA000U) & 0x01FFU] = value & 0x0FU;
            return;
        }
        const auto offset =
            (selected_ram_bank() * kRamBankSize + (address - 0xA000U)) % ram_.size();
        ram_[offset] = value;
    }
}

void Cartridge::tick(std::uint32_t t_cycles) noexcept {
    if (!header_.rtc_backed || (mbc3_rtc_[4] & 0x40U) != 0) {
        return;
    }
    // RTC advancement is deterministic normal-speed emulated time. CGB
    // double-speed scaling, wall-clock catch-up, and a persistent RTC save
    // format are not implemented. MBC30's expanded register/banking behavior
    // is also intentionally not supported.
    const auto accumulated =
        static_cast<std::uint64_t>(mbc3_rtc_cycle_remainder_) + t_cycles;
    auto elapsed_seconds = accumulated / kRtcCyclesPerSecond;
    mbc3_rtc_cycle_remainder_ = static_cast<std::uint32_t>(
        accumulated % kRtcCyclesPerSecond
    );
    while (elapsed_seconds != 0) {
        if (++mbc3_rtc_[0] < 60U) {
            --elapsed_seconds;
            continue;
        }
        mbc3_rtc_[0] = 0;
        if (++mbc3_rtc_[1] < 60U) {
            --elapsed_seconds;
            continue;
        }
        mbc3_rtc_[1] = 0;
        if (++mbc3_rtc_[2] < 24U) {
            --elapsed_seconds;
            continue;
        }
        mbc3_rtc_[2] = 0;
        auto day = static_cast<std::uint16_t>(
            mbc3_rtc_[3] | ((mbc3_rtc_[4] & 0x01U) << 8U)
        );
        if (day == 0x01FFU) {
            day = 0;
            mbc3_rtc_[4] |= 0x80U;
        } else {
            ++day;
        }
        mbc3_rtc_[3] = static_cast<std::uint8_t>(day & 0xFFU);
        mbc3_rtc_[4] = static_cast<std::uint8_t>(
            (mbc3_rtc_[4] & 0xC0U) | ((day >> 8U) & 0x01U)
        );
        --elapsed_seconds;
    }
}

const std::vector<std::uint8_t>& Cartridge::ram() const noexcept {
    return ram_;
}

std::vector<std::uint8_t>& Cartridge::ram() noexcept {
    return ram_;
}

bool Cartridge::rumble_active() const noexcept {
    return rumble_active_;
}

std::size_t Cartridge::rom_bank_count() const noexcept {
    return rom_.size() / kRomBankSize;
}

std::size_t Cartridge::selected_rom_bank(std::uint16_t address) const noexcept {
    if (header_.mapper == MapperType::rom_only) {
        return address < 0x4000U ? 0U : 1U;
    }
    if (header_.mapper == MapperType::mbc2) {
        return address < 0x4000U ? 0U : mbc2_rom_bank_ % rom_bank_count();
    }
    if (header_.mapper == MapperType::mbc3) {
        return address < 0x4000U ? 0U : mbc3_rom_bank_ % rom_bank_count();
    }
    if (header_.mapper == MapperType::mbc5) {
        return address < 0x4000U ? 0U : mbc5_rom_bank_ % rom_bank_count();
    }

    const auto low = mbc1_rom_low5_ == 0 ? 1U : mbc1_rom_low5_;
    const auto high_shift = mbc1_multicart_ ? 4U : 5U;
    const auto high = static_cast<std::size_t>(mbc1_bank_high2_) << high_shift;
    if (address < 0x4000U) {
        return mbc1_ram_mode_ ? high % rom_bank_count() : 0U;
    }

    const auto bank = high |
        (mbc1_multicart_ ? (static_cast<std::size_t>(low) & 0x0FU) : low);
    return bank % rom_bank_count();
}

std::size_t Cartridge::selected_ram_bank() const noexcept {
    if (header_.mapper == MapperType::mbc5) {
        return mbc5_ram_bank_;
    }
    if (header_.mapper == MapperType::mbc3) {
        return mbc3_ram_rtc_select_;
    }
    if (header_.mapper == MapperType::mbc1) {
        return mbc1_ram_mode_ ? static_cast<std::size_t>(mbc1_bank_high2_) : 0U;
    }
    return 0;
}

} // namespace steamgb
