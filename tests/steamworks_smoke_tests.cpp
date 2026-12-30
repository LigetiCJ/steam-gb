// SPDX-License-Identifier: Apache-2.0

#include "steamgb/cartridge.hpp"
#include "steamgb/cpu.hpp"
#include "steamgb/memory_bus.hpp"
#include "steamgb/steam_achievements.hpp"
#include "support/fake_steam_achievements.hpp"
#include "support/steamworks_test_rom.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using steamgb::Model;
using steamgb::test::FakeSteamAchievements;
using steamgb::test::FakeSteamClient;
constexpr std::string_view kTokenRule = "collect-token";
constexpr std::string_view kTokenApi = "ACH_COLLECT_TOKEN";
constexpr std::string_view kMemoryApi = "ACH_VERIFY_WORK_RAM";

void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}

std::vector<steamgb::SteamAchievementRule> approved_rules(bool include_second = false) {
    using enum steamgb::Composition;
    using enum steamgb::ValueWidth;
    using enum steamgb::Endianness;
    using enum steamgb::Predicate;
    std::vector<steamgb::SteamAchievementRule> rules{
        {{std::string(kTokenRule), And, {{0xC000, Bits8, Little, Equal, 0xA5}}},
         std::string(kTokenApi)},
    };
    if (include_second) {
        rules.push_back({{"verify-work-ram", And, {
            {0xC000, Bits8, Little, Equal, 0xA5}, {0xD000, Bits8, Little, Equal, 0x42},
        }}, std::string(kMemoryApi)});
    }
    return rules;
}

FakeSteamClient licensed_client() {
    FakeSteamClient client;
    client.published.emplace(kTokenApi);
    client.published.emplace(kMemoryApi);
    return client;
}

class RunningRom {
public:
    RunningRom(const std::filesystem::path& path, Model model)
        : cartridge_(load_rom(path)), bus_(cartridge_, model) {
        if (model == Model::cgb) cpu_.reset_cgb();
        else cpu_.reset_dmg();
        advance_until(0xC002, 1);
        check(bus_.peek8(0xC000) == 0 && bus_.peek8(0xD000) == 0x42,
              "ROM did not initialize the award marker and work RAM");
        const bool cgb = model == Model::cgb;
        check(bus_.peek8(0xC001) == (cgb ? 0xC1 : 0xD1), "ROM took wrong hardware path");
        if (cgb) {
            check((bus_.peek8(0xFF70) & 7U) == 2, "ROM did not select WRAM bank 2");
            bus_.write8(0xFF70, 3);
            check(bus_.peek8(0xD000) == 0x19, "CGB bank 3 aliased bank 2");
            bus_.write8(0xFF70, 2);
            check(bus_.peek8(0xD000) == 0x42, "CGB did not restore bank 2 RAM");
        } else {
            check(bus_.peek8(0xFF70) == 0xFF, "DMG exposed the CGB WRAM bank register");
        }
    }

    void set_button(bool pressed) {
        bus_.set_joypad_button(steamgb::MemoryBus::JoypadButton::a, pressed);
        advance_until(0xC000, pressed ? 0xA5 : 0);
    }

    void sample(steamgb::SteamAchievements& achievements) {
        achievements.sample([&](std::uint16_t address) { return bus_.peek8(address); });
    }

private:
    static steamgb::Cartridge load_rom(const std::filesystem::path& path) {
        steamgb::Cartridge cartridge;
        std::string error;
        if (!steamgb::Cartridge::load(path, cartridge, error)) throw std::runtime_error(error);
        check(cartridge.header().header_checksum_valid && cartridge.header().cgb_flag == 0x80,
              "Generated ROM has an invalid dual-mode header");
        return cartridge;
    }

    void advance_until(std::uint16_t address, std::uint8_t expected) {
        for (unsigned instruction = 0; instruction < 1000; ++instruction) {
            if (bus_.peek8(address) == expected) return;
            (void)cpu_.step(bus_);
        }
        throw std::runtime_error("ROM did not reach the expected RAM value");
    }

    steamgb::Cartridge cartridge_;
    steamgb::MemoryBus bus_;
    steamgb::Cpu cpu_;
};

void test_unlock_and_relaunch(const std::filesystem::path& path, Model model) {
    auto client = licensed_client();
    FakeSteamAchievements api(client);
    {
        RunningRom rom(path, model);
        steamgb::SteamAchievements achievements(api, approved_rules(true));
        rom.sample(achievements);
        check(achievements.steam_available() && !achievements.is_unlocked(kTokenRule) &&
                  api.set_requests.empty(), "Fresh account should begin locked");
        api.hold_callbacks = true;
        rom.set_button(true);
        rom.sample(achievements);
        check(achievements.is_unlocked(kTokenRule) && !achievements.is_stored(kTokenRule),
              "An earned achievement should wait for the store callback");
        check(api.set_requests == std::vector<std::string>{
                  std::string(kTokenApi), std::string(kMemoryApi)} &&
                  api.store_calls == 1 && client.server.empty(),
              "One ROM event should submit the two approved API names in one batch");
        rom.set_button(false);
        rom.sample(achievements);
        rom.set_button(true);
        rom.sample(achievements);
        achievements.checkpoint();
        check(api.set_requests.size() == 2 && api.store_calls == 1,
              "Repeated ROM edges must not duplicate an outstanding submission");
        api.hold_callbacks = false;
        rom.sample(achievements);
        check(achievements.is_stored(kTokenRule) && client.server.contains(kTokenApi) &&
                  api.notifications == 2, "Successful callbacks should confirm the batch");
    }
    check(api.init_calls == 1 && api.shutdown_calls == 1, "One init and shutdown per session");
    RunningRom fresh_rom(path, model);
    FakeSteamAchievements fresh_api(client);
    steamgb::SteamAchievements fresh_achievements(fresh_api, approved_rules(true));
    fresh_rom.sample(fresh_achievements);
    check(fresh_achievements.is_unlocked(kTokenRule) && fresh_achievements.is_stored(kTokenRule),
          "Relaunch did not hydrate from the mock account");
    fresh_rom.set_button(true);
    fresh_rom.sample(fresh_achievements);
    check(fresh_api.set_requests.empty() && fresh_api.store_calls == 0,
          "Relaunch resubmitted an already unlocked achievement");
}

void test_retry(const std::filesystem::path& path, Model model) {
    auto client = licensed_client();
    FakeSteamAchievements api(client);
    api.reject_next_set = true;
    api.reject_next_store = true;
    api.fail_next_store_callback = true;
    RunningRom rom(path, model);
    steamgb::SteamAchievements achievements(api, approved_rules());
    rom.sample(achievements);
    rom.set_button(true);
    rom.sample(achievements);
    check(achievements.is_unlocked(kTokenRule) && api.store_calls == 0,
          "SetAchievement rejection should preserve the local unlock");
    rom.set_button(false);
    rom.sample(achievements);
    check(api.set_requests.size() == 1, "Frame sampling should not spin on a failed submission");
    achievements.checkpoint(); // Set succeeds, StoreStats rejects synchronously.
    achievements.checkpoint(); // StoreStats accepts, queues a failed result.
    rom.sample(achievements);   // Failed callback is dispatched.
    check(!achievements.is_stored(kTokenRule) && client.server.empty() &&
              api.set_requests.size() == 2 && api.store_calls == 2,
          "Either kind of StoreStats failure must remain retryable");
    achievements.checkpoint();
    rom.sample(achievements);
    check(achievements.is_stored(kTokenRule) && api.set_requests.size() == 2 &&
              api.store_calls == 3 && api.notifications == 1,
          "Retry should store the staged award exactly once without setting it again");
}

void test_offline_and_unavailable(const std::filesystem::path& path, Model model) {
    auto client = licensed_client();
    client.online = false;
    {
        FakeSteamAchievements api(client);
        RunningRom rom(path, model);
        steamgb::SteamAchievements achievements(api, approved_rules());
        rom.sample(achievements);
        rom.set_button(true);
        rom.sample(achievements);
        rom.sample(achievements);
        check(achievements.steam_available() && achievements.is_stored(kTokenRule) &&
                  client.cached.contains(kTokenApi) && client.server.empty(),
              "Steam offline mode should store in the client cache, not the server");
    }
    {
        FakeSteamAchievements offline_relaunch(client);
        RunningRom rom(path, model);
        steamgb::SteamAchievements achievements(offline_relaunch, approved_rules());
        rom.sample(achievements);
        check(achievements.is_unlocked(kTokenRule) && offline_relaunch.set_requests.empty(),
              "Offline relaunch did not hydrate the cached award");
    }
    client.reconnect();
    check(client.server.contains(kTokenApi), "Reconnection did not sync the cache");

    for (const bool client_running : {false, true}) {
        auto unavailable_client = licensed_client();
        unavailable_client.running = client_running;
        unavailable_client.owns_app = !client_running;
        FakeSteamAchievements unavailable_api(unavailable_client);
        RunningRom rom(path, model);
        {
            steamgb::SteamAchievements achievements(unavailable_api, approved_rules());
            rom.sample(achievements);
            rom.set_button(true);
            rom.sample(achievements);
            check(!achievements.steam_available() && achievements.is_unlocked(kTokenRule) &&
                      !achievements.is_stored(kTokenRule) && unavailable_api.set_requests.empty() &&
                      unavailable_api.callback_pumps == 0,
                  "No Steam client or license must not block ROM input or local achievements");
        }
        check(unavailable_api.shutdown_calls == 0, "Must not shut down a failed initialization");
    }
}

void test_readiness_and_catalog(const std::filesystem::path& path, Model model) {
    auto client = licensed_client();
    client.stats_ready = false;
    FakeSteamAchievements api(client);
    RunningRom rom(path, model);
    steamgb::SteamAchievements achievements(api, approved_rules());
    rom.sample(achievements);
    rom.set_button(true);
    rom.sample(achievements);
    check(api.set_requests.empty(), "Must check current account state before submitting");
    client.stats_ready = true;
    achievements.checkpoint();
    rom.sample(achievements);
    check(achievements.is_stored(kTokenRule), "Checkpoint did not retry readiness");
    bool unlocked = false;
    check(!api.get_achievement("UNPUBLISHED_NAME", unlocked) &&
              !api.set_achievement("UNPUBLISHED_NAME") &&
              !client.cached.contains("UNPUBLISHED_NAME"),
          "Fake Steam accepted a name that was not published for this App ID");
}

struct TestDirectory {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("steamgb-steamworks-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TestDirectory() { check(std::filesystem::create_directory(path), "Cannot create test directory"); }
    ~TestDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--write-rom") {
            check(steamgb::test::write_steamworks_test_rom(argv[2]), "Could not write ROM");
            std::cout << "Wrote original DMG/CGB smoke-test ROM to " << argv[2] << '\n';
            return 0;
        }
        const std::string_view model_name = argc == 2 ? argv[1] : "";
        if (model_name != "dmg" && model_name != "cgb") {
            std::cerr << "Usage: steamgb_steamworks_smoke_tests dmg|cgb | --write-rom <output.gb>\n";
            return 2;
        }
        const auto model = model_name == "cgb" ? Model::cgb : Model::dmg;
        const TestDirectory directory;
        const auto path = directory.path / "steamworks-smoke.gb";
        check(steamgb::test::write_steamworks_test_rom(path), "Could not generate test ROM");
        test_unlock_and_relaunch(path, model);
        test_retry(path, model);
        test_offline_and_unavailable(path, model);
        test_readiness_and_catalog(path, model);
        std::cout << model_name << ": ROM, achievement callbacks, retry, relaunch and offline passed\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: " << exception.what() << '\n';
        return 1;
    }
}
