# Publisher handoff example: Pocket Courier

Copy this document for your game and replace the fictional details. This
is a project worksheet for the publisher and developer, not a file the
emulator reads.

## What to send your developer

| Item | Worked example |
| --- | --- |
| Game name | Pocket Courier |
| Game file and version | `PocketCourier.gbc`, beta 1.0. Send the exact file you're testing. |
| Permission to distribute | I own the game code, graphics, and soundtrack, or have written permission to ship them. |
| Steam App ID | `YOUR_NUMERIC_APP_ID`, copied from Pocket Courier's **Game** page in Steamworks. |
| First achievement | **First Delivery**, Steam API Name `ACH_FIRST_DELIVERY`. |
| What earns it | Start a new game, deliver the first parcel, and speak to the depot clerk. Award it when the game confirms the delivery. |
| Save behavior | Save at the depot, close the game, and reopen to continue at the depot. |
| First beta platform | Windows x64. Add macOS or Linux when you have a packaged build and a tester on each. |

If you wrote the game, tell your developer where it stores “delivery
complete” or share the game's source and game version. If you don't know
the memory address, the developer should identify and verify the flag for
the shipped version. The smoke-test ROM's `0xC000` address and `0xA5` value
are examples, not defaults for your game.

## What to ask for back

- A game executable that loads Pocket Courier automatically.
- A private-beta upload folder for each supported platform, with the game
  and runtime files included and a note identifying its Steam depot and
  launch executable.
- The achievement mapping for review, using the exact published API Name
  and the trigger the developer verified in the bundled ROM.
- A short record of successful library launches, save/reload, the first
  unlock, and offline play.

An example Windows folder ready to upload might look like this:

```text
pocket-courier-windows/
  PocketCourier.exe
  PocketCourier.gbc
  steam_api64.dll
  licenses/
```

This is a folder example, not a complete list of dependencies. Your build
may need SDL3 or other libraries, and the macOS and Linux layouts differ.
The developer should provide the actual launch executable and working
directory to enter in Steamworks. Test the finished folder through a
password-protected beta before releasing it. Keep ROM test fixtures, SDK
headers, uploader credentials, and `steam_appid.txt` out of this folder.

[Return to the Golden Path](../GOLDEN_PATH.md#4-upload-privately-and-test-as-a-player)
when you have the packaged build.
