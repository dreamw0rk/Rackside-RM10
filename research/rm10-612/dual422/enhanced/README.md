# Moonlight RM10 for Apple Silicon

The app is based on the pinned [Moonlight Enhanced 1.3.9 release](https://github.com/skyhua0224/moonlight-macos-enhanced/tree/v1.3.9).
It has a separate bundle ID, settings, application support directory and pairing.
It does not migrate a stock client's keys or install upstream app updates.
The RM10 preset targets the application named **RM10 HDMI** at 2304×1440,
60 Hz, HEVC Main SDR, Metal, 60 Mbit/s, with direct decoder submission.
Turn off the preset before connecting to use the host profile instead.
Only the tested geometry and format can enable the extra color plane.

## Build and check

Use an arm64 Mac with Xcode, Python 3, Meson, Ninja, CMake and FFmpeg
with hevc_videotoolbox. Choose a new directory outside cloud storage.
The script checks the exact upstream Git revisions and archive digests.
If the rolling XCFramework asset changes, supply the pinned archive or
review the update first. The output app is ad hoc signed for local use.

```sh
bash build-app.sh "$HOME/Developer/rm10-mac-new"
```

The script links the pinned local Sparkle binary to satisfy upstream
references. Feed and automatic updates are disabled. The arm64 build
retains OpenSSL ARMv8 crypto and the upstream macOS file provider.
The zero-context patch is valid only on the exact release commit checked
by the script. The separate overlay generator is for shader tests only.

Run the release binary's test with no network or pairing. It exercises
both menu switches, real HEVC decoding, texture attachment and GPU work.

```sh
EXE="$HOME/Applications/Moonlight RM10.app/Contents/MacOS/Moonlight RM10" python3 -B smoke_app.py
bash verify.sh /path/to/unmodified/v1.3.9/Limelight/Stream/VideoDecoderRenderer.m
```

The latter test evaluates the original ycbcrToRgb kernel against 1,440
rows of synthetic color. It checks the legacy whole-frame guard and the
new tile path, including one-byte changes to Y and UV, a stale generation
and a sequence gap. It reads no live video.

## Live operation

Enable Adaptive 4:2:2 in the RM10 Moonlight video settings while idle.
The server extension described in [ADAPTIVE.md](../ADAPTIVE.md) is required.
Pair this separate app and connect to RM10 HDMI. Toggle RM10 → Adaptive
4:2:2 with F9 or Option+Command+9. This changes local composition only.
The server can continue sending detail, so F9 alone cannot benchmark the
throughput cost of the ISP selfpath. The menu shows recently enhanced
frames and falls back to 4:2:0 when no matching detail is available.

The base stays on its VideoToolbox surface. The private HEVC suffix SEI
carries one independently coded vertical chroma residual or a generation ID.
One extra hardware decoder is allowed in flight. No wait is introduced for
its result. When zero-wait metadata can correspond to the preceding frame,
the app compares both decoded planes with the immediate predecessor in
64×32 blocks. Mismatches copy current chroma twice to agree with the
upstream integer shader reads. A gap rejects all delayed detail. Equality
after lossy compression cannot establish HDMI sample equality. The
reconstruction is approximate and still has half horizontal chroma resolution.

## Measurement

In the private test directory with an existing pinned pairing under
build/private, use the standard test/run.py with a new label ending in 23.
The tool checks for an idle server and cancels only its own launch.
The desktop, input and session keys are excluded from the logs.

```sh
python3 -I -B "$REPO/src/moonlight/test/run.py" "$RM10_HOST" live \
  --mac 2304 --mbps 60 --seconds 25 --label liveflip23 --toggle \
  --enhanced "$HOME/Applications/Moonlight RM10.app/Contents/MacOS/Moonlight RM10"
python3 -B "$LAB/metal_report.py" . liveflip23 --seconds 20
```

For an independent renderer test build the existing probe with
RM10_METAL_PIPE=1 and add --external-receiver. This alternative sends
in-memory HEVC decode units through an anonymous pipe into the same
renderer. Do not mix these results with direct network runs.
Collect <label>.rows, .socket, .tail, build/<label>-0-live.metal, and
monotonic clock samples in clock.txt from the same boot. Times reported
by metal_report.py are in ms as median, p95 and maximum since capture SOF.
R marks decoder submission, D decoded color ready, Q Metal submission and
G completion. P is optional; a masked window can have missing presentation
callbacks. Do not infer actual panel FPS from sparse P or from G.
The area metric weights each GPU frame equally and counts only applied
tiles. Switch segments include warmup. Standard metrics exclude 2 seconds
of warmup and use a fixed 20-second source interval. Effective FPS counts
unique completed frames associated with that interval.

## First-time pairing on RC2.4

The network request must contain exactly 16 random salt bytes. PairManager
keeps the additional four PIN bytes only in the local input to the key
derivation function. Both SHA-1 and SHA-256 paths use that full local input.
The app does not log either value. Earlier RM10 builds sent a 20-byte value
and the server rejected it before requesting approval. Update the client
before pairing. Confirm the new code only on the intended host.
