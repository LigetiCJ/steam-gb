# Steam achievements and App ID setup

Steam GB supports a single-ROM product build. A product can run entirely
offline or use the optional Steamworks achievement adapter. A real Steam
unlock requires the product's own App ID, published achievement definitions,
and an authorized test account. You can build and test local play first.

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
After SDK initialization, the adapter checks the actual App ID before sending
any achievements. A mismatch disables Steam awards and uses standalone local
saves.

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

### Test profiles without Steam

Use `--achievements path/to/rules.achievements` or put a sidecar named
`My Game.gbc.achievements` beside `My Game.gbc` in a standalone build. The
format starts with `steamgb-achievements 1`, then has one or more blocks:

```text
steamgb-achievements 1
rule collect-token ACH_COLLECT_TOKEN and
test 0xc000 8 le eq 0xa5
end
```

Use `-` instead of an API name for a local-only rule. Use `and` or `or` to
combine tests. A test specifies address, width (`8`, `16`, `32`), byte order
(`le`, `be`), and predicate:

- `eq`, `ne`, `lt`, `le`, `gt`, `ge` each take a comparison value.
- `masked-eq` takes a comparison value followed by a mask.
- `masked-set` and `masked-clear` each take a mask.

Numbers are decimal or `0x` hexadecimal; `#` begins a comment. Local
achievements are persisted separately from cartridge saves and are never
queued for later submission as Steam achievements.

## 3. Build the single-ROM product

Configure with the exact ROM you will distribute and an optional reviewed
profile. Linux product builds use OpenSSL Crypto for ROM verification; macOS
and Windows use their system libraries.

```sh
cmake -S . -B build/my-game \
  -DSTEAMGB_PACKAGE_APP=ON \
  -DSTEAMGB_GAME_ROM="/path/to/My Game.gbc" \
  -DSTEAMGB_GAME_PROFILE="/path/to/reviewed.achievements"
cmake --build build/my-game --config Release
cmake --install build/my-game --config Release --prefix dist/my-game
```

The build installs the game beside the executable or `Steam GB.app` and
checks its contents against the compiled fingerprint. It accepts only the
approved game, so it doesn't use `steamapp.ini`, a picker, or external
achievement profiles. Use a canonical cartridge image without trailing
padding or a dumper-specific bank layout. Rebuild the product whenever you
change its ROM or profile. If the Linux package build cannot locate the
license for your OpenSSL build, pass `-DSTEAMGB_OPENSSL_LICENSE=/path/to/LICENSE`.

To add Steamworks, reconfigure with `-DSTEAMGB_STEAM_APP_ID=<your-app-id>`
and `-DSTEAMGB_STEAMWORKS_SDK=/path/to/official/sdk`. Use target-compatible
SDL and SDK builds, including both architectures for a universal macOS
bundle. The adapter loads the SDK redistributable dynamically, verifies the
App ID, and processes achievement callbacks on the emulation thread. Failed
initialization falls back to standalone play. Client offline mode can still
use Steam's cache; awards earned with no Steam connection to the client stay
local.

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
   bundle's `Contents/MacOS` and sign and notarize the complete bundle. Keep
   the SDK headers, import libraries, and uploader credentials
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

## 6. Configure Steam Input and Auto-Cloud

- **Steam Input:** use a gamepad configuration that emits standard controller
  buttons. Steam GB consumes those through SDL's gamepad interface. Test the
  configuration and F1/Guide settings on Steam Deck before publishing your
  official layout.
- **Steam Auto-Cloud:** set one cross-platform root with a `battery.sgb` pattern,
  no recursion, and subdirectory
  `SteamGB/Steam-<APP_ID>/saves/{64BitSteamID}/<ROM_ID>`. Point the Windows root
  at AppData Roaming, and use root overrides for `MacAppSupport` and
  `LinuxXdgDataHome` with the same subdirectory. Use the 16-digit cartridge
  directory name from the product's save folder as `<ROM_ID>`. Check the
  resolved paths in Steamworks and test synchronization on the private branch.
- The app uses an account-specific save directory when Steam identifies the
  user, including in Steam's offline mode. Without an available account it
  uses the separate `saves/standalone` slot. Don't sync that slot, player
  two's saves, `battery.lock`, recovery copies, or settings. If a save changes
  while the emulator runs, it leaves the changed file alone and tries to
  preserve unsaved cartridge data in `battery-recovery*.sgb` at exit. Restore
  a recovery copy explicitly with `--import-battery` and `--replace-save`.

Steamworks references: [SDK setup and initialization](https://partner.steamgames.com/doc/sdk/api),
[Stats and Achievements](https://partner.steamgames.com/doc/features/achievements),
[ISteamUserStats](https://partner.steamgames.com/doc/api/ISteamUserStats),
[SteamPipe uploads](https://partner.steamgames.com/doc/sdk/uploading), and
[testing on Steam](https://partner.steamgames.com/doc/store/testing).
