# Steamworks Integration Plan

## Decision and scope

Treat each Steam game listing as its own product and executable configuration: it bundles the emulator runtime, the game content it is licensed to distribute, and that listing's achievement profile. Each listing has its own Steam **App ID**, and all Steam achievements for that product are configured against that App ID. A shared emulator codebase is fine; a generic emulator product that accepts arbitrary games and tries to switch Steam identity at runtime is not the integration model.

Single-player emulation must remain playable without Steam connectivity. Steamworks adds optional account achievements, overlay/input conveniences, and (later) transport; it is not a prerequisite for starting or continuing a local game. Link-cable gameplay is explicitly deferred: initially expose no working remote link transport, or make the link option report “not available yet,” rather than implying that a stub can connect.

Steamworks notes below refer to Valve's public documentation. Anything marked **Partner access required** must be configured or tested through the Steamworks partner account for the relevant App ID.

## Product identity, startup, and test strategy

### App identity and launch

1. Create a distinct Steam **Game** application for each separately listed title. An App is the library/store/community identity; one product generally maps to one App ID. Keep a release manifest per product containing its App ID, platform executables/depot layout, bundled game-content revision, achievement profile revision, and approved rule-ID-to-API-name mapping. Do not derive the App ID from a ROM, profile, command-line option, environment variable, or user setting.
2. Launch the product's normal executable from its Steam library entry. Initialize Steamworks once in the process. Optionally call `SteamAPI_RestartAppIfNecessary()` as the first Steamworks call when direct launches should relaunch through Steam; if it returns true, exit promptly. If Steam cannot initialize, continue in standalone/offline gameplay mode and disable Steam-dependent features. Do not make Steam login or network availability a gate for local play.
3. The SDK documents `steam_appid.txt` in the process working directory as a **developer testing aid** for direct/debugger launches, and explicitly says not to ship it. Use the actual product App ID in local test setups, remove the file from every uploaded depot, and test the installed Steam launch path as well. It is not a production identity-switching mechanism. See the [Steam distribution guide](STEAM_DISTRIBUTION_GUIDE.md) for the product setup procedure.
4. Do not advertise or implement “App ID override” as a supported generic-emulator capability. The supported model here is a build/configuration tied to its own listing's App ID. `steam_appid.txt` is only for development; it does not turn arbitrary games launched by a generic emulator into supported per-game Steam products.

### Testing checklist

- **Partner access required:** complete onboarding, create each App, set its release/platform/depot configuration, define achievements, and publish the changes. Steam's API returns failure for an achievement name that is missing or whose configuration has not been published.
- Test API calls first with a developer-owned license and the appropriate Developer Comp package. Confirm that the package includes the app and depots being tested; having uploaded a depot does not automatically grant the developer account access to it.
- Upload a private build and test its Steam library launch, overlay, first run, update, and clean uninstall. Use a password-protected beta branch for release-candidate testing; use a separate Steam Playtest App ID if a broad external test should be isolated from the primary App.
- Exercise achievements with test accounts: locked at first launch, unlock and notification, relaunch persistence, already-unlocked state, and store failure/retry. Keep a documented test-only clear/reset procedure; never expose reset functionality in the public build.
- Test Steam online, Steam client offline mode, Steam client not running, no network, and API initialization failure separately. Verify single-player works in all cases, and verify no `steam_appid.txt`, SDK headers, uploader credentials, or developer-only data enter release depots.
- Run the packaged build on every supported OS and CPU architecture, not just the developer machine. Confirm that missing Steam runtime files degrade gracefully rather than preventing gameplay.

### Local SDK-free smoke test

With `STEAMGB_BUILD_TESTS=ON`, run the DMG and CGB tests:

```sh
cmake -S . -B build/steamworks-smoke -DSTEAMGB_BUILD_APP=OFF -DSTEAMGB_BUILD_TESTS=ON
cmake --build build/steamworks-smoke --config Debug
ctest --test-dir build/steamworks-smoke -C Debug -R steamgb_steamworks_smoke --output-on-failure
```

Both tests generate the same original ROM into a temporary directory and run
it through the cartridge loader, CPU, memory bus, and joypad input. The ROM
chooses its path from the boot register values, checks independent WRAM banks
on CGB, and writes the achievement marker only after an A-button press. To
keep a copy for local debugging, run the built `steamgb_steamworks_smoke_tests`
executable with `--write-rom build/steamworks-smoke.gb`.

`SteamAchievements` drives the reviewed rule-to-API-name mappings through an
SDK-independent client interface. The test-only fake models license and
catalog checks, cached account state across relaunches in the test, callbacks,
set/store rejection and retry, Steam-offline caching and reconnection, and
initialization failure. A test uses two unlocks to verify they share a single
store request. Checkpoints retry failures; ordinary frame sampling doesn't
retry a failing request every frame. If Steam can't initialize, earned awards
remain local to that session. The fake doesn't link to Steam or exercise
Valve's overlay, Steam Cloud, Steam Input, or networking.

## Runtime packaging: Windows, macOS, Linux

Use the Steamworks SDK redistributables for the target platform and architecture; do not bundle Steam client binaries. Package the matching runtime library beside the executable or in the OS-required application-bundle location, and link against the corresponding import/static link artifact per Valve's SDK instructions.

| Platform | Runtime package |
| --- | --- |
| Windows | Matching `steam_api.dll` / `steam_api64.dll` beside the executable; link with the matching `steam_api.lib` / `steam_api64.lib`. Include only the architecture actually built. |
| macOS | `libsteam_api.dylib` inside the `.app` bundle's `Contents/MacOS` (Executables) location. Valve documents the dylib as providing x64 and arm64. Sign and notarize the complete app bundle, including the dylib, as part of the macOS release pipeline. |
| Linux / SteamOS | Matching `libsteam_api.so` beside the executable and link to it. Build and ship the correct ABI/architecture for each Linux depot; test on the supported Steam Runtime/SteamOS targets. Do not assume that one architecture's `.so` serves another. |

Keep SDK headers and link-time libraries in the build environment; ship only the API runtime redistributable files permitted by the Steamworks SDK terms. Add a packaging check that inspects the final depot for the expected runtime, architecture, and absence of development artifacts. The emulator, ROM/content assets, and profile are product content and need their own redistribution rights; Steamworks distribution does not grant those rights.

## Achievement integration (`ISteamUserStats`)

### Lifecycle

Keep Steamworks behind an optional adapter (for example, a `SteamAchievementSink`) so the emulator/profile evaluator remains independent of Steam headers and can be unit-tested without the SDK.

1. Call `SteamAPI_Init()` once, check its result, and only use Steam interfaces after successful initialization. If it fails, leave the Steam adapter disabled and run the game normally.
2. Pump `SteamAPI_RunCallbacks()` regularly on the same thread that owns callback dispatch (Valve recommends frequent dispatch, commonly once per frame and at least once per second). Ensure the application keeps pumping callbacks during transitions and shutdown long enough to process outstanding results.
3. On an initialized Steam client, read the current account's achievement state via `ISteamUserStats::GetAchievement()` before sending any new unlocks. Depending on SDK/client generation, `RequestCurrentStats()` may be unnecessary/deprecated because the Steam client preloads stats; follow the headers/docs shipped with the SDK version actually integrated. If a stats request is used, treat it as asynchronous and gate stats/achievement access on a successful `UserStatsReceived_t` callback rather than assuming the request succeeded immediately.
4. Seed the in-memory evaluator's unlocked state from Steam before evaluating new triggers. For each newly earned eligible rule, call `SetAchievement(apiName)`; after one or more successful sets, call `StoreStats()` at the unlock/checkpoint boundary. Do not call `StoreStats()` every emulated frame.
5. Handle `UserAchievementStored_t` for per-achievement store/notification results and `UserStatsStored_t` for the overall store result. Log a concise diagnostic for failure and allow a later retry; do not roll back or block gameplay on a failed upload. Call `SteamAPI_Shutdown()` during orderly process teardown.
6. Steam documents that its local cache supports stats/achievement API use in offline mode and stores uncommitted changes for a later online session. Therefore, when Steam is running in its own offline mode, use the normal API path and let Steam reconcile. When Steam initialization is entirely unavailable (for example, client not running), there is no Steam cache/API to accept writes: either accept that achievements earned in that run are not submitted, or implement a minimal, bounded local pending-unlock queue for this product and replay it only after a later successful initialization. If such a queue is chosen, persist only approved achievement IDs, deduplicate entries, and make it disposable/versioned; do not maintain a second authoritative copy of Steam's complete stats.

### Map profile rule IDs to pre-registered achievement API names

Steam achievement **API Names** are configured and published in the Steamworks App Admin page and are scoped to one App ID. They are not dynamically created by `SetAchievement()`. Keep the rule engine's stable rule ID separate from the Steam API name, with a build-controlled mapping such as:

| Profile rule ID | Steam API Name | Status |
| --- | --- | --- |
| `defeat_final_boss` | `ACH_DEFEAT_FINAL_BOSS` | registered for this App ID |
| `collect_all_items` | `ACH_COLLECT_ALL_ITEMS` | registered for this App ID |

At product build/release time, validate that every mapped API name is present in the listing's reviewed/published achievement manifest and that each Steam API name exists in App Admin. The profile evaluator emits rule IDs; the adapter resolves only IDs in this allowlist and passes only the mapped Steam API name to `SetAchievement()`. Unknown IDs, duplicate IDs, malformed profiles, and unregistered mappings remain local-only and must never be forwarded to Steam.

Prefer an immutable, bundled profile for the achievements promoted on the Steam store. If profile import is supported, treat imported profiles as untrusted user data: validate address spans, widths, predicates, sizes, and IDs; do not allow them to create or rename Steam achievements. A user-imported rule can unlock a Steam achievement only if both its rule ID and canonical rule definition match the shipped product's approved manifest; matching an ID while changing its address/predicate is not sufficient. Otherwise the rule is local-only. This prevents arbitrary imported definitions from choosing names or crossing into another listing's App ID.

The current evaluator calls out newly unlocked rules by their profile IDs and evaluates predicates against emulated memory addresses; this maps cleanly to the adapter boundary. Achievement evaluation and UI must remain correct even when the adapter is absent. The Steam client validates the API name and published configuration; the client-side emulator's memory and rule evaluation are not tamper-proof.

## Offline behavior, trust, security, and privacy

- **Offline single-player is a release requirement.** A Steam outage, absent client, unowned development App ID, unavailable overlay, or stats callback failure must not stop emulation, save loading, or local input. Report Steam feature unavailability without repeatedly interrupting the player.
- Steam client offline mode can use its cached achievement data; full Steam absence cannot. Document the product's policy for achievements earned while the client/API is unavailable (not submitted, or locally queued and retried). Do not represent an offline/local queue as a verified Steam unlock until Steam confirms it.
- Address-based client rules are inherently forgeable by a user controlling the process, memory, profile, or save data. Treat these achievements as an honor-system, single-player feature; do not use them for prizes, economy, rankings, anti-cheat decisions, or other security-sensitive entitlements. Steamworks client-side achievement APIs are not server-side proof.
- Never request, collect, or store Steam passwords or Steam authentication tokens. Do not ship a Steam Web API publisher key or uploader credentials in the executable/configuration. This client-only stats integration needs the Steamworks SDK/API, not a publisher Web API key. Keep Steam Guard/build-upload credentials on authorized release machines/accounts.
- Collect no gameplay telemetry for this integration beyond what Steamworks itself needs to deliver the explicitly enabled Steam feature. Do not upload ROM bytes, save states, profile files, raw emulated memory, or unrelated personal data. Avoid placing account identifiers in logs; if diagnostics require identity, use a short-lived local diagnostic path and redact it.
- Profiles and imported content are untrusted input. Enforce file-size and parser limits, reject unsupported schema versions, and never execute profile data as code. Avoid remote profile fetching in the initial release.
- Provide a clear privacy notice for any optional feature that transmits user files/state to Steam Cloud or publishes game activity through Rich Presence. Respect the user's Steam Cloud and privacy settings.

## Optional Steam features (not launch blockers)

- **Steam Input:** First ensure the normal controller path works with Steam Input's gamepad-emulation mode and supports simultaneous keyboard/mouse and gamepad input where practical. A deeper `ISteamInput` implementation with action manifests, in-game glyphs, and a published recommended configuration is a follow-up. **Partner access required** to configure/publish the official controller configuration and set relevant partner-side options. Do not require Steam Input for controller support.
- **Steam Cloud:** Optional for compact save files and carefully selected per-user configuration. Configure quota and file paths under the App ID in Steamworks, use a cross-platform path for portable save formats, and publish the settings. **Partner access required.** Do not cloud-sync the bundled ROM, the installed emulator, transient caches, or arbitrary imported files. Save-state conflicts need a user-visible policy (keep both/choose, or versioned names); Steam synchronization is not a semantic merge of emulator state. Local saves remain usable when Cloud is disabled/offline.
- **Rich Presence:** Optional and single-player-appropriate (for example, a coarse “Playing” or chapter/status string). Keep it non-sensitive, short, localized where shown, and clear it at exit. Use `ISteamFriends::SetRichPresence`; no presence value should reveal imported filenames, local paths, or raw user activity. **Partner access required** for App Admin localization/configuration of enhanced display strings; the client SDK calls are made by the game.
- Do not make Steam overlay access a dependency. Test the game with overlay disabled and on all supported render backends before advertising overlay-dependent convenience features.

## Deferred link-cable transport: Steam Networking Sockets

Later, implement link cable as a separate transport interface under the emulated serial/link-cable layer. Steam's `ISteamNetworkingSockets` is message-oriented rather than a byte stream and supports reliable/unreliable delivery, authenticated peers, encryption, and Steam Datagram Relay paths. A transport adapter must therefore packetize the emulated serial protocol explicitly, define connect/host/peer selection and disconnect behavior, bound queues, and integrate socket status/message callbacks into the emulator's timing model. Do not assume reliable message delivery has hardware link-cable timing or determinism: measure latency and define rollback/buffering or a conservative emulation policy before promising game compatibility.

For an initial later milestone, use Steam networking only when both players are signed into Steam and are running the same product/App ID; keep local single-player and local two-player behavior independent. Test loss, latency, disconnect, suspend/resume, and Steam unavailable. Steam networking via the Steamworks SDK and Valve relay is a partner-facing Steam feature; Valve's open-source GameNetworkingSockets library is separately available, but the open-source library alone does not grant access to Steam's relay network. **Partner access and per-App configuration/testing are required** for the Steamworks/Valve-network path. No networking socket or link-cable capability is implied by the current stub.

## Required accounts, configuration, and release artifacts

### Required before shipping a listing

- Steamworks partner account with completed identity, tax, bank/payment, and agreement onboarding. A Steam Direct product submission fee is required per product/App, subject to Valve's current onboarding rules and fee credits.
- One App ID per listed product, created by an authorized partner administrator; Steamworks SDK access; store page, release state, supported platform settings, depots/builds, and a package/license setup that lets customers and the test accounts install the build.
- Product-specific achievement list (stable API Names, localized names/descriptions/icons, hidden flags as appropriate) created in App Admin and **published** for that App ID. Record an owned manifest and mapping in the release pipeline; avoid renaming API Names after release.
- Steamworks SDK redistributables for each supported target, build/upload tooling, platform signing/notarization as applicable, and a SteamPipe depot layout. Steamworks build/upload secrets stay out of source, depots, and customer machines.
- Legally distributable bundled game content, emulator and third-party notices/licenses, profile/schema version, and a privacy policy/store disclosure appropriate to shipped features.

The Steamworks client API does **not** require embedding a publisher Web API key, Steam password, or server secret for this achievement flow. A partner account, App ID setup, and SDK redistributables are required to configure, upload, and validate the Steam product. Optional features add the corresponding App Admin configuration: Cloud paths/quota, Steam Input actions/configuration, Rich Presence localization, and later networking integration.

## Implementation blockers and go/no-go criteria

1. **Partner onboarding and product access:** no App ID, partner permissions, or SDK access means the real achievement path, published definitions, depot upload, and account-level testing cannot be completed. A placeholder/test App ID is not a shippable substitute for each product's real identity.
2. **Product/content rights:** Steam listing and SDK access do not confer rights to distribute commercial ROMs, game assets, names, artwork, trademarks, or bundled third-party code. Confirm rights for every per-game bundle before store submission; otherwise a bundled-content listing is blocked.
3. **Achievement catalog/profile governance:** every intended Steam unlock needs a stable, published API Name and a reviewed rule mapping for that product. Imported profile rules cannot safely become arbitrary Steam achievements; if product requirements demand that, it conflicts with the fixed, App-ID-scoped API catalog and needs redesign.
4. **Trust expectations:** client memory-address triggers cannot prove achievement legitimacy. If a feature or marketing promise depends on cheating-resistant awards, client-only `ISteamUserStats` is insufficient; a trusted server/game-server design and Steamworks configuration would be a separate project.
5. **Offline semantics:** decide whether awards earned while Steam is completely unavailable are intentionally lost for Steam purposes or queued locally for replay. Test the chosen behavior without making Steam a gameplay dependency.
6. **Cross-platform deliverability:** per-OS library, architecture, signing, runtime search-path, and Steam launch validation are release gates. Missing redistributables, a leaked development app-id file, or an unsupported ABI blocks that platform depot.
7. **Cloud conflicts, profile imports, and saves:** no Cloud rollout until file selection, schema migration, conflict recovery, and privacy are designed. Imported-profile size/schema/security validation is required before enabling imports in a consumer build.
8. **SDK wiring:** local smoke tests verify achievement-state hydration through the fake. The product executable still needs a Steamworks SDK adapter and calls to sample and checkpoint its bundled profile.
9. **Link cable:** serial timing, transport packetization, peer/lobby UX, suspend/resume, and latency behavior are unimplemented. Do not list online link cable as supported until end-to-end compatibility tests pass on the Steamworks networking path.
10. **Store review and release readiness:** App configuration, content, supported platforms, and actual Steam-launched gameplay must be ready for Valve's review and the account's current release prerequisites. Release timing and requirements can change; verify them in the partner portal at submission time.

## Official references

- [Steamworks Applications and App IDs](https://partner.steamgames.com/doc/store/application)
- [Steamworks onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding)
- [Steamworks API Overview: redistributables, initialization, App ID testing, callbacks](https://partner.steamgames.com/doc/sdk/api)
- [Steamworks Stats and Achievements: setup, lifecycle, offline behavior](https://partner.steamgames.com/doc/features/achievements)
- [`ISteamUserStats` API reference](https://partner.steamgames.com/doc/api/ISteamUserStats)
- [Testing on Steam: Dev Comp packages, Playtest, and branches](https://partner.steamgames.com/doc/store/testing)
- [Steam Cloud](https://partner.steamgames.com/doc/features/cloud)
- [Steam Input developer guide](https://partner.steamgames.com/doc/features/steam_controller/getting_started_for_devs)
- [Enhanced Rich Presence](https://partner.steamgames.com/doc/features/enhancedrichpresence)
- [`ISteamNetworkingSockets` API reference](https://partner.steamgames.com/doc/api/ISteamNetworkingSockets)
