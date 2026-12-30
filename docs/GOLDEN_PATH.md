# Golden path: publish your Game Boy game on Steam

Start with a finished Game Boy or Game Boy Color game file. The goal is for a
player to click **Play** in Steam and go straight into **your game**, with the
emulator handling the controls, video, audio, and saves in the background.

**What works today:** Steam GB can play `.gb` and `.gbc` files, save
battery-backed game data, and [open a bundled ROM on launch](../README.md#bundling-a-rom).
It can also [test achievement rules locally](STEAM_DISTRIBUTION_GUIDE.md#test-profiles-without-steam)
or [build a single-ROM Steamworks product](STEAM_DISTRIBUTION_GUIDE.md#3-build-the-single-rom-product).
**What still needs Steamworks access:** configuring the App ID and testing
real unlocks and Steam Cloud through a private branch.

## 1. Play your game outside Steam

Before packaging a game, read the [use and liability disclaimer](../README.md#use-and-liability-disclaimer).

Use the `.gb` or `.gbc` file you made or have permission to distribute. Keep a
copy of that exact file so your developer and testers are all using the same
version. Use the [README build instructions](../README.md#build) or ask your
developer for a build of Steam GB for your computer.

For a test build in `build/integration`, open a terminal in the project
folder and run the appropriate command. Replace the example path with your
own game file. Keep the quotation marks if its path contains spaces.

**macOS or Linux**

```sh
./build/integration/steam-gb "/path/to/My Game.gbc"
```

**Windows (PowerShell, Release build)**

```powershell
.\build\integration\Release\steam-gb.exe "C:\Games\My Game.gbc"
```

Your developer may give you the executable in a different folder. On Windows
it may also be in `build\integration` without a `Release` subfolder.

Use the arrow keys to move, **Z** for A, **X** for B, **Enter** for Start, and
**Backspace** for Select. A supported gamepad works too. Play beyond the
title screen and try any special controls, effects, or late-game scenes your
game depends on. If the game supports saving, save in-game, close the
emulator, reopen the same ROM, and check that it can continue. The app prints
the battery-save location.

**You're ready to continue when** the game plays and, if supported, resumes
from a save without Steam.

## 2. Set up the game's Steam listing

Sign in to the [Steamworks partner portal](https://partner.steamgames.com/)
and follow [Valve's onboarding instructions](https://partner.steamgames.com/doc/gettingstarted/onboarding).
Create a **Game** application for your title and copy its **App ID** from
the app's admin page. That's Steam's number for your game. A depot ID is
different: it identifies a set of files, such as the Windows build.

If you want achievements, start with **one** that's easy to reproduce, such
as *First Delivery*. In your app's **Stats & Achievements** page, enter the
display name and choose a stable **API Name**, such as `ACH_FIRST_DELIVERY`.
The API Name is what the software uses to refer to that award. Add the
required descriptions and icons, then publish the settings in Steamworks.

**You're ready to continue when** you can give your developer the game file,
the App ID, the achievement API Name, and a plain-language description of
what a player should do to earn it.

## 3. Get a build made for your game

Copy the [publisher handoff example](examples/PUBLISHER_HANDOFF.md), fill in
your game's details, and send it to your developer. Ask for a build that:

- Opens your game as soon as the player clicks **Play**. Players should not
  have to find a ROM, type a command, or configure an App ID.
- Uses your game's fixed App ID and only awards achievements for your
  bundled game. For example, your developer can connect the game's
  “first delivery complete” memory flag to `ACH_FIRST_DELIVERY`.
- Still plays and saves if Steam isn't running or the player is offline.
- Includes the libraries each advertised platform needs, and comes with
  labelled folders ready to upload to the corresponding Steam depots.

Give your developer the [technical distribution guide](STEAM_DISTRIBUTION_GUIDE.md)
for the actual Steamworks integration. The [local examples](examples/README.md)
include an original test ROM generator and an App ID template for checking
the development setup. These are training and testing assets. Upload your
own game, not the example ROM. `steam_appid.txt` is for direct debug launches
and must not go in the uploaded build; Steam supplies the App ID when it
launches an installed title.

**You're ready to continue when** you have a packaged build for each system
you plan to advertise and your developer has verified its first achievement
against your App ID.

## 4. Upload privately and test as a player

In Steamworks, configure a depot for each platform you ship and make sure
your test account has access to the app and those depots. Have your developer
or build operator follow [Valve's SteamPipe guide](https://partner.steamgames.com/doc/sdk/uploading)
to upload the folders. Put the uploaded build on a **password-protected beta
branch** so it isn't the build customers receive. In the Steam client, open
your game's **Properties → Betas** and enter the beta password.

On each advertised system, install the beta through Steam and click **Play**
in the library. Check:

- [ ] It starts the correct game without asking for files.
- [ ] Keyboard or gamepad input, sound, and display work.
- [ ] An in-game save loads after exiting and clicking **Play** again.
- [ ] A test account can earn the achievement once and still sees it on its
  Steam profile after relaunching.
- [ ] Playing and saving still work without a live Steam connection.
- [ ] The uploaded folders contain no `steam_appid.txt`, test ROMs,
  development credentials, or SDK-only files.

If a check fails, note the system, the beta build, what you did, and what
happened. Send that to your developer and repeat the check on the next beta.

## 5. Release the build you tested

Follow [Valve's release process](https://partner.steamgames.com/doc/store/releasing)
for store, build, and review requirements. When those are complete, promote
the tested build to the branch players will receive. Open the library entry
and check that the live build is the one that passed the beta checklist.

For updates, test the new build on the private branch first. Check that a
save made by the previous build still loads before promoting the update.
