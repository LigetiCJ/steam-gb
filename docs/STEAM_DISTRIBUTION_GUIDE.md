# Steam achievements and App ID setup

Steam GB has a RAM-address achievement evaluator, an achievement submission
service, and a fake Steam adapter for local tests. **The SDL executable does
not yet link to the Steamworks SDK or submit real achievements.** The steps
below describe what to wire into a product build and how to verify it before
uploading a depot.

For a first-time walkthrough, start with the [Golden Path](GOLDEN_PATH.md).
The [publishing examples](examples/README.md) include a worked handoff,
the App ID template, and steps to generate and test the example ROM.

## 1. Assign the product its Steam App ID

1. In Steamworks, open the **Game** application for the title you are
   distributing. Copy its numeric **App ID** from App Admin. You'll need
   partner access to that application and an account licensed to install its
   development build.
2. Put that number in the title's **build configuration**, together with its
   bundled game, achievement rules, and rule-to-API-name mapping. Use one
   fixed App ID per game listing. Share the emulator source across products,
   then build a separate product executable or configuration for each one.
3. Use the same App ID for the app's achievements, SteamPipe build, and
   launch configuration. A depot ID or package ID is not an App ID. A package
   controls access; a depot contains files.

The build configuration gives the emulator an **expected** App ID. It does
not set Steam's production runtime identity: Steam supplies that identity
when the player launches the installed product from its library entry.
After successful SDK initialization, compare `SteamUtils()->GetAppID()` to
the expected ID before enabling achievement submission. On mismatch,
disable Steam awards, log the expected and actual IDs, and leave local
gameplay and saves available.

Keep the Steam product tied to its bundled game. The standalone emulator can
still open arbitrary ROM files, but those files must not earn a product's
Steam achievements or change its App ID.

## 2. Publish achievements in Steamworks

In the correct application's **Stats & Achievements** admin page, create an
achievement for each approved rule. Set the display name, description, and
icons, and **publish** the changes. Record the exact **API Name**; the
localized display name is not what the SDK receives.

| Local rule ID | Published Steam API Name | Trigger in the bundled game |
| --- | --- | --- |
| `collect-token` | `ACH_COLLECT_TOKEN` | In the development ROM, pressing A writes `0xA5` to the 8-bit value at `0xC000` |

Keep the mapping with the bundled profile. `SteamAchievementRule` pairs an
emulator rule with its Steam API Name. The rule declares the address, width,
endianness, predicate, and comparison value; establish those from the
specific bundled game revision. The table above is an example, not an
existing achievement in Steam App Admin. Use your shipped game's triggers in a
product build. Imported or user-edited profiles
must not be allowed to invent Steam API Names or substitute a trigger for a
shipped rule.

## 3. Wire the Steamworks SDK into the product build

Download the SDK from Steamworks. Add an opt-in product build in
[`CMakeLists.txt`](../CMakeLists.txt) that takes a local SDK directory and
the product's expected App ID. Validate the App ID and require the matching
SDK files when that build is enabled. Keep Steam headers and linking in the
product's adapter target, outside `steamgb_core`. There is no existing
Steamworks CMake switch in this repository yet.

Implement [`SteamAchievementApi`](../include/steamgb/steam_achievements.hpp)
with the real client calls:

| Adapter operation | SDK behavior |
| --- | --- |
| `initialize()` | Call `SteamAPI_Init()`. Require a usable `SteamUserStats()` interface and verify the App ID. If initialization succeeds but validation fails, shut the API down before returning `false`. |
| `get_achievement()` | Call `ISteamUserStats::GetAchievement()` to hydrate already-unlocked awards. Follow the installed SDK's stats-readiness contract; if it requires `RequestCurrentStats()`, wait for a successful `UserStatsReceived_t` callback before returning achievement state. |
| `set_achievement()` | Call `ISteamUserStats::SetAchievement()` with the published API Name. A successful call stages the award; it does not confirm the store. |
| `store_stats()` | Call `ISteamUserStats::StoreStats()` for the pending batch. Return whether Steam accepted the request. |
| `run_callbacks()` | Call `SteamAPI_RunCallbacks()` on the owning thread. Translate `UserStatsStored_t` into the batch result and `UserAchievementStored_t` into an award notification. Only dispatch events for the product's App ID. Do not treat a notification as confirmation of the entire batch. |
| `shutdown()` | Unregister callbacks and call `SteamAPI_Shutdown()` once after a successful initialization. |

In the SDL runtime ([`src/main.cpp`](../src/main.cpp)), construct the adapter
and `SteamAchievements` with that title's bundled rules. The adapter must
outlive the session. Sample at a stable point after emulation has advanced,
typically once per emulated frame, using a non-mutating memory read:

```cpp
// Inside the product's emulation loop, when an emulated frame is complete.
achievements.sample([&bus](std::uint16_t address) {
    return bus.peek8(address);
});
```

Use `checkpoint()` on a bounded cadence to retry transient set/store failures.
Keep processing Steam callbacks even when no new emulated frame is produced.
At orderly exit, give pending stores time to complete without indefinitely
delaying shutdown. If Steam rejects stats as invalid, follow the SDK's
refresh and reconciliation guidance before retrying. Do not issue
`StoreStats()` every frame.

Steam client offline mode and a missing Steam client are different tests:
the running client may accept an award into its offline cache. If the API
cannot initialize at all, local rule evaluation can still work, but the
current service does not persist a queue of awards for later submission.
Neither condition should block the game or local saves.

## 4. Test with the development App ID file

First run the [SDK-free DMG and CGB smoke tests](STEAMWORKS_INTEGRATION_PLAN.md#local-sdk-free-smoke-test).
They verify the ROM-to-RAM-to-achievement path and retry behavior using the
fake; they do not test the Steam client.

To generate the matching development ROM and App ID example locally, run the
following from the project root after building the SDK-free smoke-test target:

```sh
mkdir -p test-roms/assets/steamworks-example
./build/steamworks-smoke/steamgb_steamworks_smoke_tests --write-rom \
  test-roms/assets/steamworks-example/steamworks-example.gb
cp -n docs/examples/steam_appid.txt.example \
  test-roms/assets/steamworks-example/steam_appid.txt
```

The original dual-mode ROM exercises both DMG and CGB paths and triggers
`collect-token` through a RAM write when A is pressed. It is a headless test
fixture and does not draw a game screen. The generated files stay in the
Git-ignored assets directory. The [App ID template](examples/steam_appid.txt.example)
contains a placeholder, so Steam cannot use it as-is.

For a direct or debugger launch of the **SDK-enabled product build**, start
the Steam client with a developer account that owns the app. Replace the
placeholder with only your product's numeric App ID, then copy
`steam_appid.txt` to the process **working directory**. Set the debugger's
working directory explicitly if necessary. This file lets the SDK find
the App ID when Steam did not launch the process.

Trigger an achievement. Confirm the successful storage callback, then
relaunch and verify that the award hydrates as already unlocked without a
second store request. Delete `steam_appid.txt` before testing the installed
Steam build. Never upload it to a depot or rely on it for production identity.

## 5. Package and verify the installed Steam build

1. Package the executable, game content you are licensed to distribute, and
   its approved profile together. Keep local test ROMs and fixtures out of
   the depot.
2. Include the matching Steamworks API redistributable for each platform:
   `steam_api64.dll` for a 64-bit Windows build, `libsteam_api.dylib` for
   macOS, and `libsteam_api.so` for Linux. Use the layout and runtime search
   path required by that platform; on macOS, place the dylib in the app
   bundle's `Contents/MacOS` and sign and notarize the complete bundle. A
   directly linked build needs the runtime file even when the Steam client
   is closed. Keep the SDK headers, import libraries, and uploader credentials
   out of the depots.
3. In SteamPipe, target the game's own `AppID` and map the appropriate
   platform depot IDs. In Steamworks, set the launch executable and working
   directory for each platform. Upload the build to a password-protected
   beta branch and install it using an account with access to the app and
   depots.
4. Launch **from the Steam library** without `steam_appid.txt`. Confirm the
   reported App ID matches the game's configuration. Test a fresh unlock,
   relaunch persistence, already-unlocked behavior, and failure/retry. Repeat
   with Steam offline and the client closed, checking that local gameplay and
   saves still work. Verify the packaged build on Windows, macOS, and Linux
   before promoting it to the release branch.

Steamworks references: [SDK setup and initialization](https://partner.steamgames.com/doc/sdk/api),
[Stats and Achievements](https://partner.steamgames.com/doc/features/achievements),
[ISteamUserStats](https://partner.steamgames.com/doc/api/ISteamUserStats),
[SteamPipe uploads](https://partner.steamgames.com/doc/sdk/uploading), and
[testing on Steam](https://partner.steamgames.com/doc/store/testing).
