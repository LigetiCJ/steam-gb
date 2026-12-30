// SPDX-License-Identifier: Apache-2.0

#include "product.hpp"
#include "product_config.hpp"

#include <array>
#include <limits>

#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif

namespace steamgb::frontend {
namespace {

constexpr std::size_t kSha256Bytes = 32;
using Digest = std::array<std::uint8_t, kSha256Bytes>;

bool hash_rom(std::span<const std::uint8_t> rom, Digest& digest) {
#if defined(__APPLE__)
    if (rom.size() > std::numeric_limits<CC_LONG>::max()) return false;
    return CC_SHA256(rom.data(), static_cast<CC_LONG>(rom.size()), digest.data()) != nullptr;
#elif defined(_WIN32)
    if (rom.size() > std::numeric_limits<ULONG>::max()) return false;
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    // BCrypt's input parameter is non-const but the API does not modify it.
    const auto result = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(rom.data()),
                                   static_cast<ULONG>(rom.size()), digest.data(),
                                   static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return result >= 0;
#else
    unsigned length = 0;
    return EVP_Digest(rom.data(), rom.size(), digest.data(), &length, EVP_sha256(), nullptr) == 1 &&
           length == digest.size();
#endif
}

} // namespace

bool is_approved_rom(const Cartridge& cartridge) {
    Digest digest{};
    static_assert(kProductFingerprint.size() == kSha256Bytes * 2);
    if (!hash_rom(cartridge.rom_image(), digest)) return false;
    constexpr std::string_view digits = "0123456789abcdef";
    for (std::size_t i = 0; i < digest.size(); ++i) {
        if (digits[digest[i] >> 4U] != kProductFingerprint[2 * i] ||
            digits[digest[i] & 0xFU] != kProductFingerprint[2 * i + 1]) return false;
    }
    return true;
}

} // namespace steamgb::frontend
