// SPDX-License-Identifier: Apache-2.0

#include "product.hpp"
#include "product_config.hpp"

#include <SDL3/SDL_loadso.h>
#include <steam/steam_api_flat.h>

#include <cstring>
#include <iostream>

namespace steamgb::frontend {
namespace {

class Steamworks final : public SteamAchievementApi {
public:
    explicit Steamworks(const std::filesystem::path& sdl_base) {
        auto executable_directory = sdl_base;
#ifdef __APPLE__
        if (sdl_base.filename() == "Resources" && sdl_base.parent_path().filename() == "Contents") {
            executable_directory = sdl_base.parent_path() / "MacOS";
        }
#endif
        const auto path = (executable_directory / STEAMGB_STEAM_RUNTIME).u8string();
        library_.reset(SDL_LoadObject(reinterpret_cast<const char*>(path.c_str())));
    }

    bool initialize() override {
        const auto symbol_for = [](std::string prefix, std::string_view version) {
            return prefix + std::string(version.substr(version.size() - 3));
        };
        const auto user_stats_name = symbol_for("SteamAPI_SteamUserStats_v", STEAMUSERSTATS_INTERFACE_VERSION);
        const auto steam_utils_name = symbol_for("SteamAPI_SteamUtils_v", STEAMUTILS_INTERFACE_VERSION);
        const auto steam_user_name = symbol_for("SteamAPI_SteamUser_v", STEAMUSER_INTERFACE_VERSION);
        if (!library_ ||
            (!bind(init_flat_, "SteamAPI_InitFlat") && !bind(init_legacy_, "SteamAPI_Init")) ||
            !bind(shutdown_, "SteamAPI_Shutdown") ||
            !bind(user_stats_, user_stats_name.c_str()) ||
            !bind(steam_utils_, steam_utils_name.c_str()) ||
            !bind(steam_user_, steam_user_name.c_str()) ||
            !bind(steam_id_, "SteamAPI_ISteamUser_GetSteamID") ||
            !bind(app_id_, "SteamAPI_ISteamUtils_GetAppID") ||
            !bind(get_, "SteamAPI_ISteamUserStats_GetAchievement") ||
            !bind(set_, "SteamAPI_ISteamUserStats_SetAchievement") ||
            !bind(store_, "SteamAPI_ISteamUserStats_StoreStats") ||
            !bind(dispatch_init_, "SteamAPI_ManualDispatch_Init") ||
            !bind(get_pipe_, "SteamAPI_GetHSteamPipe") ||
            !bind(dispatch_frame_, "SteamAPI_ManualDispatch_RunFrame") ||
            !bind(next_callback_, "SteamAPI_ManualDispatch_GetNextCallback") ||
            !bind(free_callback_, "SteamAPI_ManualDispatch_FreeLastCallback")) {
            return false;
        }
        // InitFlat returns ESteamAPIInitResult (zero for success); older SDKs
        // exported the boolean SteamAPI_Init instead.
        if (init_flat_ ? init_flat_(nullptr) != 0 : !init_legacy_()) return false;
        auto* utils = steam_utils_();
        auto* user = steam_user_();
        stats_ = user_stats_();
        pipe_ = get_pipe_();
        const auto actual_id = utils ? app_id_(utils) : 0U;
        account_ = user ? steam_id_(user) : 0;
        if (!stats_ || !pipe_ || !account_ || actual_id != kProductAppId) {
            if (actual_id != kProductAppId) {
                std::cerr << "Steam App ID mismatch: expected " << kProductAppId << ", got " << actual_id << '\n';
            }
            shutdown_();
            stats_ = nullptr;
            account_ = 0;
            return false;
        }
        dispatch_init_();
        return true;
    }

    void shutdown() noexcept override {
        if (stats_) shutdown_();
        stats_ = nullptr;
        account_ = 0;
    }

    std::uint64_t account_id() const noexcept override { return account_; }

    bool get_achievement(std::string_view name, bool& unlocked) override {
        return stats_ && get_(stats_, std::string(name).c_str(), &unlocked);
    }

    bool set_achievement(std::string_view name) override {
        return stats_ && set_(stats_, std::string(name).c_str());
    }

    bool store_stats() override { return stats_ && store_(stats_); }

    std::vector<SteamAchievementEvent> run_callbacks() override {
        std::vector<SteamAchievementEvent> events;
        if (!stats_) return events;
        dispatch_frame_(pipe_);
        CallbackMsg_t message{};
        // Bound work per frame, even if the client has a large callback backlog.
        for (unsigned i = 0; i < 128 && next_callback_(pipe_, &message); ++i) {
            UserStatsStored_t stored{};
            const bool is_store = message.m_iCallback == UserStatsStored_t::k_iCallback &&
                message.m_pubParam && message.m_cubParam == static_cast<int>(sizeof(stored));
            if (is_store) std::memcpy(&stored, message.m_pubParam, sizeof(stored));
            free_callback_(pipe_);
            if (is_store && CGameID(stored.m_nGameID).AppID() == kProductAppId) {
                events.push_back({SteamAchievementEvent::Kind::stats_stored, stored.m_eResult == k_EResultOK, {}});
            }
        }
        return events;
    }

private:
    template<class Function>
    bool bind(Function& function, const char* name) {
        function = reinterpret_cast<Function>(SDL_LoadFunction(library_.get(), name));
        return function != nullptr;
    }

    std::unique_ptr<SDL_SharedObject, decltype(&SDL_UnloadObject)> library_{nullptr, SDL_UnloadObject};
    ISteamUserStats* stats_{};
    HSteamPipe pipe_{};
    std::uint64_t account_{};
    int (S_CALLTYPE *init_flat_)(char*){};
    bool (S_CALLTYPE *init_legacy_)(){};
    decltype(&SteamAPI_Shutdown) shutdown_{};
    decltype(&SteamAPI_SteamUserStats) user_stats_{};
    decltype(&SteamAPI_SteamUtils) steam_utils_{};
    decltype(&SteamAPI_SteamUser) steam_user_{};
    decltype(&SteamAPI_ISteamUser_GetSteamID) steam_id_{};
    decltype(&SteamAPI_ISteamUtils_GetAppID) app_id_{};
    decltype(&SteamAPI_ISteamUserStats_GetAchievement) get_{};
    decltype(&SteamAPI_ISteamUserStats_SetAchievement) set_{};
    decltype(&SteamAPI_ISteamUserStats_StoreStats) store_{};
    decltype(&SteamAPI_ManualDispatch_Init) dispatch_init_{};
    decltype(&SteamAPI_GetHSteamPipe) get_pipe_{};
    decltype(&SteamAPI_ManualDispatch_RunFrame) dispatch_frame_{};
    decltype(&SteamAPI_ManualDispatch_GetNextCallback) next_callback_{};
    decltype(&SteamAPI_ManualDispatch_FreeLastCallback) free_callback_{};
};

} // namespace

std::unique_ptr<SteamAchievementApi> make_steamworks_api(const std::filesystem::path& sdl_base) {
    return std::make_unique<Steamworks>(sdl_base);
}

} // namespace steamgb::frontend
