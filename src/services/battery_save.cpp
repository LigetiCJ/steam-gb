// SPDX-License-Identifier: Apache-2.0

#include "steamgb/battery_save.hpp"
#include "steamgb/cartridge.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace steamgb {
namespace {

constexpr std::array<std::uint8_t, 8> kMagic{'S', 'T', 'E', 'A', 'M', 'G', 'B', 1};
constexpr std::size_t kHeaderSize = kMagic.size() + 16;

std::uint64_t wall_seconds() {
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return seconds > 0 ? static_cast<std::uint64_t>(seconds) : 0;
}

void append_u64(std::vector<std::uint8_t>& data, std::uint64_t value) {
    for (unsigned shift = 0; shift < 64; shift += 8) {
        data.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

std::uint64_t read_u64(std::span<const std::uint8_t, 8> data) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < data.size(); ++i) {
        value |= static_cast<std::uint64_t>(data[i]) << (8 * i);
    }
    return value;
}

std::vector<std::uint8_t> save_file(std::uint64_t id, std::uint64_t timestamp,
                                    std::span<const std::uint8_t> data) {
    std::vector<std::uint8_t> file(kMagic.begin(), kMagic.end());
    file.reserve(kHeaderSize + data.size());
    append_u64(file, id);
    append_u64(file, timestamp);
    file.insert(file.end(), data.begin(), data.end());
    return file;
}

bool read_exact(const std::filesystem::path& path, std::vector<std::uint8_t>& data,
                std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Cannot open " + path.string();
        return false;
    }
    if (!input.read(reinterpret_cast<char*>(data.data()),
                    static_cast<std::streamsize>(data.size())) ||
        input.peek() != std::char_traits<char>::eof() || input.bad()) {
        error = "Unexpected save size or read failure: " + path.string();
        return false;
    }
    return true;
}

bool replace_file(const std::filesystem::path& path, std::span<const std::uint8_t> data,
                  std::string& error) {
    auto temporary = path;
    temporary += ".tmp";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    output.close();
    std::error_code ec;
    if (output) {
        std::filesystem::rename(temporary, path, ec);
        if (!ec) return true;
        error = "Cannot replace " + path.string() + ": " + ec.message();
    } else {
        error = "Cannot write " + temporary.string();
    }
    std::filesystem::remove(temporary, ec);
    return false;
}

std::filesystem::path unused_save_path(const std::filesystem::path& directory,
                                      const std::string& stem, std::string& error) {
    std::error_code ec;
    auto path = directory / (stem + ".sgb");
    for (unsigned suffix = 1; std::filesystem::exists(path, ec) && !ec; ++suffix) {
        path = directory / (stem + "-" + std::to_string(suffix) + ".sgb");
    }
    if (ec) {
        error = "Cannot inspect backup path: " + ec.message();
        return {};
    }
    return path;
}

std::intptr_t acquire_lock(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return handle == INVALID_HANDLE_VALUE ? -1 : reinterpret_cast<std::intptr_t>(handle);
#else
    const int fd = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0) return fd;
    ::close(fd);
    return -1;
#endif
}

} // namespace

BatterySave::~BatterySave() {
    if (lock_ == -1) return;
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(lock_));
#else
    ::close(static_cast<int>(lock_));
#endif
}

bool BatterySave::open(const std::filesystem::path& root, std::string& error) {
    if (lock_ != -1) {
        error = "This save session has already been opened.";
        return false;
    }
    const auto& header = cartridge_.header();
    if (!header.battery_backed || (header.ram_size == 0 && !header.rtc_backed)) {
        return true;
    }

    rom_id_ = cartridge_.rom_identifier();
    std::ostringstream directory_name;
    directory_name << std::hex << std::setw(16) << std::setfill('0') << rom_id_;
    const auto directory = root / directory_name.str();
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        error = "Cannot create save directory " + directory.string() + ": " + ec.message();
        return false;
    }
    lock_ = acquire_lock(directory / "battery.lock");
    if (lock_ == -1) {
        error = "Cannot lock save directory (in use or unwritable): " + directory.string();
        return false;
    }
    path_ = directory / "battery.sgb";
    last_data_ = cartridge_.battery_data();
    const bool exists = std::filesystem::exists(path_, ec);
    if (ec) {
        error = "Cannot inspect " + path_.string() + ": " + ec.message();
        return false;
    }
    if (!exists) {
        loaded_ = true;
        return true;
    }

    std::vector<std::uint8_t> bytes(kHeaderSize + last_data_.size());
    if (!read_exact(path_, bytes, error)) return false;
    const std::span<const std::uint8_t> file(bytes);
    const auto data = file.subspan(kHeaderSize);
    if (!std::equal(kMagic.begin(), kMagic.end(), bytes.begin()) ||
        read_u64(file.subspan<8, 8>()) != rom_id_ ||
        !cartridge_.restore_battery_data(data)) {
        error = "Unrecognized or incompatible save: " + path_.string();
        return false;
    }
    last_data_.assign(data.begin(), data.end());
    last_wall_seconds_ = read_u64(file.subspan<16, 8>());
    last_file_ = std::move(bytes);
    const auto now = wall_seconds();
    if (last_wall_seconds_ != 0 && now > last_wall_seconds_) {
        cartridge_.advance_rtc_seconds(now - last_wall_seconds_);
    }
    loaded_ = true;
    return true;
}

bool BatterySave::disk_unchanged(std::string& error) const {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path_, ec);
    if (!ec && !exists && last_file_.empty()) return true;
    if (!ec && exists && !last_file_.empty()) {
        std::vector<std::uint8_t> current(last_file_.size());
        if (!read_exact(path_, current, error)) return false;
        if (current == last_file_) return true;
    }
    error = "Save changed on disk during this session: " + path_.string();
    return false;
}

bool BatterySave::import_ram(const std::filesystem::path& source, bool replace,
                             std::string& error) {
    const auto ram_size = cartridge_.header().ram_size;
    if (!loaded_ || ram_size == 0) {
        error = "This cartridge has no battery-backed RAM to import.";
        return false;
    }
    std::vector<std::uint8_t> ram(ram_size);
    if (!read_exact(source, ram, error)) return false;
    if (!disk_unchanged(error) || !backup_before_import(replace, error)) return false;
    if (!cartridge_.import_battery_ram(ram)) {
        error = "Cartridge rejected the raw save.";
        return false;
    }
    last_data_.clear(); // Persist explicitly imported RAM even if unchanged.
    return flush(error);
}

bool BatterySave::backup_before_import(bool replace, std::string& error) const {
    if (last_file_.empty()) return true;
    if (!replace) {
        error = "A save already exists. Use --replace-save to back it up and replace it.";
        return false;
    }
    const auto backup = unused_save_path(path_.parent_path(), "battery-before-import", error);
    return !backup.empty() && replace_file(backup, last_file_, error);
}

bool BatterySave::import_battery(const std::filesystem::path& source, bool replace,
                                  std::string& error) {
    if (!loaded_) {
        error = "This cartridge has no persistent save to import.";
        return false;
    }
    const auto original = cartridge_.battery_data();
    std::vector<std::uint8_t> bytes(kHeaderSize + original.size());
    if (!read_exact(source, bytes, error)) return false;
    const std::span<const std::uint8_t> file(bytes);
    const auto data = file.subspan(kHeaderSize);
    if (!std::equal(kMagic.begin(), kMagic.end(), bytes.begin()) ||
        read_u64(file.subspan<8, 8>()) != rom_id_) {
        error = "The cartridge save is incompatible with this ROM.";
        return false;
    }
    if (!disk_unchanged(error)) return false;
    if (!cartridge_.restore_battery_data(data)) {
        error = "The cartridge rejected the save payload.";
        return false;
    }
    if (!backup_before_import(replace, error) ||
        !disk_unchanged(error) || !replace_file(path_, bytes, error)) {
        (void)cartridge_.restore_battery_data(original);
        return false;
    }
    last_wall_seconds_ = read_u64(file.subspan<16, 8>());
    last_data_.assign(data.begin(), data.end());
    last_file_ = std::move(bytes);
    const auto now = wall_seconds();
    if (last_wall_seconds_ != 0 && now > last_wall_seconds_) {
        cartridge_.advance_rtc_seconds(now - last_wall_seconds_);
    }
    return true;
}

std::filesystem::path BatterySave::preserve_unsaved(std::string& error) const {
    if (!loaded_) return {};
    const auto data = cartridge_.battery_data();
    if (data == last_data_) return {};
    const auto path = unused_save_path(path_.parent_path(), "battery-recovery", error);
    const auto timestamp = std::max(last_wall_seconds_, wall_seconds());
    if (path.empty() || !replace_file(path, save_file(rom_id_, timestamp, data), error)) return {};
    return path;
}

bool BatterySave::flush(std::string& error) {
    if (path_.empty()) return true;
    if (!loaded_) {
        error = "Cannot write a save that failed to load.";
        return false;
    }
    auto data = cartridge_.battery_data();
    if (last_data_ == data) return true;
    if (!disk_unchanged(error)) return false;
    const auto timestamp = std::max(last_wall_seconds_, wall_seconds());
    auto file = save_file(rom_id_, timestamp, data);
    if (!replace_file(path_, file, error)) return false;
    last_data_ = std::move(data);
    last_file_ = std::move(file);
    last_wall_seconds_ = timestamp;
    return true;
}

} // namespace steamgb
