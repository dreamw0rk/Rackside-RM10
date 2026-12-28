# Install Prizma

[Overview](../../README.md) · [Русский](../../README.ru.md) · [Downloads](https://github.com/dreamw0rk/Rackside-RM10/releases/tag/prizma-0.41) · [MCP](mcp.md) · [Verification](checks.md)

## Check the host first

The RM10 must already offer an **RM10 HDMI** application through a compatible Moonlight service and support PIN pairing. A working browser KVM page alone does not establish compatibility. Read the [host overview](../../src/moonlight/README.md) and [experimental RM10 notes](../../research/rm10-612/SLOT.md) before making device changes. The Apple client release contains no firmware or installer for the board.

Connect the target's HDMI output to the RM10. Connect its USB input link if you need a mouse and keyboard. Keep the client and board on a trusted network where the board's private IPv4 address is reachable.

## Verify the download

Save [SHA256SUMS](https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/SHA256SUMS) in the same directory as the ZIP. In Terminal, change to that directory and run the command for the file you downloaded. The expected result ends in `OK`.

```sh
grep '  Prizma-Daily-0.41.zip$' SHA256SUMS | shasum -a 256 -c -
```

```sh
grep '  Prizma-Mobile-0.7.0-Xcode.zip$' SHA256SUMS | shasum -a 256 -c -
```

A checksum detects a change to the file. It does not establish the publisher's identity.

## Mac

1. On an Apple Silicon Mac running macOS 27 or later, extract [Prizma Daily 0.41](https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/Prizma-Daily-0.41.zip).
2. Move **Prizma Daily 0.41.app** into Applications. This build has an ad hoc signature and has not been notarized by Apple. If macOS blocks it, you can [build locally](#build-from-source).
3. Close any other copy of Prizma before opening this one. Versions share saved profiles and pairings.
4. Press **⌘N** and add the board's address. Use **ⓘ** to select a saved computer without launching it. Enable **Только просмотр** for a view-only session.

| Shortcut | Action |
| :--- | :--- |
| **⌘F** | Search saved connections |
| **⌘P** | Find a command |
| **⌘,** | Open settings, including [MCP](mcp.md) |
| **⌃⌘F** | Enter or leave full screen |
| **⌘D** | Disconnect |

## iPhone and iPad

1. On a Mac, extract the [Prizma Mobile Xcode project](https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/Prizma-Mobile-0.7.0-Xcode.zip). Open `Prizma-Mobile/src/prizma-ios/Prizma.xcodeproj`. The archive includes the headers and libraries for arm64 devices and arm64 simulators.
2. Select the **Prizma** target. Choose your team under **Signing & Capabilities** and use a bundle identifier available to that team. For upgrades, retain the signing identity and identifier used for your existing app.
3. Select an iPhone or iPad with hardware HEVC and iOS or iPadOS 17 or later. Build and install through Xcode. The archive contains source and dependencies. It does not contain a signed IPA or a provisioning profile.
4. Allow local network access when prompted. Add the RM10 with **+**. Use **Параметры** on the favorite card or **ⓘ** in the list to change video settings.

## Pair and connect

Choose **Подключиться**. When Prizma shows a four-digit PIN, select **Продолжить** and enter the code on the RM10 touchscreen or under **Доступ** on its device panel within 45 seconds. Confirm the expected client before approving it. A Mac and an iPhone pair independently.

For a saved pairing, **Проверить** checks availability without starting video. On mobile, **Включить ввод** enables input for the active session. Tap with two fingers for a right click, pinch to zoom and use **Завершить** to disconnect. The [mobile guide](../../src/prizma-ios/README.md) covers the keyboard, external display and gesture modes in Russian.

### If something looks wrong

| Symptom | What to check |
| :--- | :--- |
| No app or pairing prompt | Confirm the **RM10 HDMI** service, address, network access and pairing support. Check that the host is free. |
| Video but no input | Check the USB link, host input permission and the view-only switch. On mobile, re-enable input after focus returns. |
| Fewer frames than expected | Start at 60 fps. For 120 fps, check for an actual 1080p120 input and a compatible host and display. A selected rate is a request. |
| 4:2:0 still appears | Enhanced 4:2:2 requires a compatible host, capture profile and bitrate. The mobile indicator changes only after enhanced frames are displayed. |
| No HDMI sound on mobile | Mobile 0.7.0 starts sessions without HDMI audio. |
| The MCP client reports `off` | This is the normal state before local approval. See [agent access](mcp.md). |

## Build from source

Use a full Xcode installation with the Metal toolchain on Apple Silicon. Both clients use a pinned [Moonlight Common C revision](https://github.com/moonlight-stream/moonlight-common-c/tree/268247a0165e806bfd842b4adb2442b269213e04) and its submodules. The build scripts apply [local changes](../../src/rackside-native/quiet-core.py) in a build directory, including removal of the automatic mouse wake-up at connection time.

```sh
git clone --branch prizma-0.41 --single-branch https://github.com/dreamw0rk/Rackside-RM10.git
cd Rackside-RM10
```

### macOS

Install Git, Python 3, CMake, Homebrew OpenSSL 3 and Opus. Run these commands from the repository root.

```sh
brew install cmake openssl@3 opus
cd src/rackside-native
export OUT="$HOME/Library/Caches/local.mindw0rk.Prizma/build"
./build.sh
codesign --verify --deep --strict "$OUT/Prizma.app"
python3 -IB agent/check-mcp.py "$OUT/Prizma.app"
```

The app is built for the host macOS major version. The optional protocol check lists tools and reads status. It never requests a frame or input. No local panel checkout or MCP client is required.

### iOS and iPadOS

For a fresh checkout, install CMake, Git, XcodeGen, Python 3 and Perl. Run from the repository root.

```sh
brew install cmake xcodegen
cd src/prizma-ios
./check.sh
./deps.sh
xcodegen generate
open Prizma.xcodeproj
```

[deps.sh](../../src/prizma-ios/deps.sh) downloads and verifies OpenSSL 3.5.9, then builds the arm64 libraries for both SDKs. If you set `PRIZMA_BUILD` to a custom absolute path, use the same build setting in Xcode. The prepared Xcode ZIP already references its own `deps` folder.

See [offline checks](checks.md) to test the clients before connecting any hardware.
