# Release checks

[Prizma 0.41](https://github.com/dreamw0rk/Rackside-RM10/releases/tag/prizma-0.41) · [Install and build](README.md) · [Mac test record](mac-0.41.json) · [MCP](mcp.md)

These checks use synthetic video, isolated profiles and simulated devices. They do not measure end-to-end latency on a physical RM10. The illustrations on the landing page combine AppKit and UIKit captures with presentation frames. The saved computers and codes are test data.

## Mac · 0.41 (46)

| Check | Observed result |
| :--- | :--- |
| Clean arm64 build | The executable matched the release build byte for byte. The app and embedded helper passed strict signature verification. |
| Connections and preferences | Light and dark appearances, search, favorites, profile selection, video options and consent dialogs exercised in AppKit. |
| Pointer comparison | 6,720 scenes compared against the 0.39 Metal shader. Decisions and output pixels matched across 1,920 encoded cases and 4,800 stress cases. |
| MCP | The helper reported 11 tools and `off` before authorization. Tests with simulated frames and input covered denial, approval, stale frames, focus changes, expiry and process exit. |
| Device window | 17 panel tests and 5 profile tests passed using test responses and temporary files. |

[Light window](images/home.webp) · [Dark window](images/home-dark.webp) · [Video settings](images/options.webp) · [Session banner](images/active.webp)

### Repeat on a Mac

After the [Mac build](README.md#macos), use the same shell and stay in `src/rackside-native`. The pointer replay needs FFmpeg with the `hevc_videotoolbox` encoder. The image tests need a Metal-capable desktop.

```sh
export ML_CLIENT="${ML_CLIENT:-$OUT/moonlight-common-c}"
python3 -IB agent/check-mcp.py "$OUT/Prizma.app"
bash tests/ui.sh
bash tests/agent.sh
bash tests/pointer.sh
bash tests/single-replay.sh
bash tests/decode-queue.sh
bash tests/mouse-delivery.sh
bash tests/motion-input.sh
bash tests/session-tools.sh
bash tests/presentation-feedback.sh
bash tests/color.sh
bash tests/effects.sh
bash tests/text_capture.sh
python3 -IB tests/check.py
python3 -IB tests/test_device_bridge.py
python3 -IB -m unittest discover -s ../prizma-admin/tests
```

The replay generates two NV12 sequences from [cursor geometry](../../src/rackside-native/tests/fixtures/Arrows.c) and compiles the [0.39 reference shader](../../src/rackside-native/tests/fixtures/Video-0.39.metal) locally. An existing reference library can be supplied through `PRIZMA_REFERENCE_METALLIB`. For an additional MCP SDK check, point `PRIZMA_SDK_PYTHON` at a Python environment with the MCP SDK installed before running `tests/agent.sh`.

## iPhone and iPad · 0.7.0 (14)

| Check | Observed result |
| :--- | :--- |
| Release compilation | arm64 builds succeeded for `iphoneos` and `iphonesimulator` from a clean source tree and the unpacked Xcode project. Code signing was disabled for these checks. |
| Touch and keyboard | 34,680 touch points checked across zoom, rotation and display layouts. Keyboard tests covered 208 legends, shortcuts and partial-send failures. |
| Saved computers | Offline editing, migration, favorites, per-host preferences and conflicting edits exercised. |
| UIKit | 12 hidden Mac Catalyst layouts rendered with sample data. No real session or device check was dispatched. |

[Light connection card](images/mobile-light.webp) · [Dark connection card](images/mobile-dark.webp)

The layout host exercises the UIKit table controllers and local illustration assets. System bars may differ on iOS. These are build and layout checks. No iPhone app or simulator runtime was launched for release validation.

From `src/prizma-ios`, run

```sh
./check.sh
bash Tests/preview.sh
```

With the Xcode project and dependencies ready, use a fresh derived data directory for an unsigned build.

```sh
derived=$(mktemp -d)
xcodebuild -project Prizma.xcodeproj -scheme Prizma -configuration Release \
  -destination 'generic/platform=iOS' -derivedDataPath "$derived" \
  ARCHS=arm64 CODE_SIGNING_ALLOWED=NO build
xcodebuild -project Prizma.xcodeproj -scheme Prizma -configuration Release \
  -destination 'generic/platform=iOS Simulator' -derivedDataPath "$derived" \
  ARCHS=arm64 CODE_SIGNING_ALLOWED=NO build
```

Hardware decoding, external display routing, actual network conditions and the feel of remote input still need a physical setup.
