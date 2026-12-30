# Steam publishing examples

New to publishing? Start with the [Golden Path](../GOLDEN_PATH.md). Use the
[technical distribution guide](../STEAM_DISTRIBUTION_GUIDE.md) when wiring the
Steamworks SDK.

| Example | Use it to |
| --- | --- |
| [Publisher handoff](PUBLISHER_HANDOFF.md) | Describe your game, App ID, achievement, and release expectations for a developer. |
| [App ID template](steam_appid.txt.example) | Create a development-only `steam_appid.txt` with your real App ID. |
| [Example achievement profile](steamworks-example.achievements) | Load the sample trigger with `--achievements`, or compile it into a local product test build. |
| [Original ROM generator](../../tests/support/steamworks_test_rom.hpp) | Reproduce the example ROM from source without downloading any game. |
| [DMG and CGB smoke tests](../../tests/steamworks_smoke_tests.cpp) | See the test ROM drive the achievement service through a fake Steam client. |

## Generate and test the example locally

Run these commands in the repository root. This test build needs a C++20
compiler and CMake, but does not need SDL3, Steam, or the Steamworks SDK.

```sh
cmake -S . -B build/steamworks-smoke -DSTEAMGB_BUILD_APP=OFF -DSTEAMGB_BUILD_TESTS=ON
cmake --build build/steamworks-smoke --config Debug --target steamgb_steamworks_smoke_tests
ctest --test-dir build/steamworks-smoke -C Debug -R steamgb_steamworks_smoke --output-on-failure
```

Expect two passing tests, one for Game Boy (DMG) and one for Game Boy Color
(CGB). To keep a copy of the ROM, generate it into the ignored local assets
folder:

**macOS or Linux**

```sh
mkdir -p test-roms/assets/steamworks-example
./build/steamworks-smoke/steamgb_steamworks_smoke_tests --write-rom \
  test-roms/assets/steamworks-example/steamworks-example.gb
cp -n docs/examples/steam_appid.txt.example \
  test-roms/assets/steamworks-example/steam_appid.txt
```

**Windows (PowerShell, Visual Studio generator)**

```powershell
$example = "test-roms/assets/steamworks-example"
New-Item -ItemType Directory -Force $example | Out-Null
.\build\steamworks-smoke\Debug\steamgb_steamworks_smoke_tests.exe --write-rom "$example/steamworks-example.gb"
if (-not (Test-Path "$example/steam_appid.txt")) {
    Copy-Item docs/examples/steam_appid.txt.example "$example/steam_appid.txt"
}
```

The ROM generator does not overwrite an existing example. Use a fresh
filename if you want another copy. The test ROM does not draw a game screen:
pressing A changes the byte at `0xC000`, which the smoke test maps to
`ACH_COLLECT_TOKEN`. The test checks a second award and separate CGB RAM
banks as well. These tests do not award anything on a real Steam account.

The copied App ID file is a template until you replace its contents with
the numeric App ID for your own product. For a real SDK-enabled debug
launch, it goes in the executable's working directory. Keep the generated
ROM and `steam_appid.txt` local; neither belongs in a Steam depot.
