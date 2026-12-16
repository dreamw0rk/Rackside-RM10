# Prizma for Apple Silicon

[Native 0.3 on live HDMI](PACING.md) · [Native 0.2 benchmark and validation](METAL.md) · [Native 0.1 direct UDP and pointer latency](DIRECT.md)

Experimental single-window KVM client for the RM10 HDMI application. Four HDMI modes, negotiated 60 Hz, SDR BT.709 video range and HEVC at 10–60 Mbit/s requested. No audio playback, gamepad, clipboard, recording, discovery or auto-updater. The streaming core is moonlight-common-c at revision 268247a0165e806bfd842b4adb2442b269213e04 with its pinned ENet and nanors submodules. The client uses local IPv4, mutually authenticated HTTPS and the pinned server leaf. The host must be idle.

The main decoder requests hardware VideoToolbox, passes NV12 via CoreVideo textures to Metal and keeps only the latest pending picture. The common four-byte Annex B slice layout is repacked in place after fragment assembly. Three-byte prefixes and discontinuous slices have a separate conversion path. Native 0.2 compares decoded blocks on the GPU and reconstructs chroma while rendering. Both VideoToolbox surfaces remain GPU inputs. The default shader uses a vertex-only prepass with no rasterization. A compute pipeline and the CPU reference are fallbacks. See the shared [Adaptive 4:2:2 adapter](../../research/rm10-612/dual422/enhanced/RM10Color.h). A delayed residual is only applied to matching 64 × 32 blocks of consecutive frames. Generation mismatch, missing detail or a malformed grid leaves the base picture available.

## Prizma 0.13

**⌘I → Режим цвета** offers separate **4:4:4 · 1080p RGB** and **4:4:4 · 1440p RGB** entries. The latter uses 2304 × 1440 and requires the experimental RM10 RGB Wide service. An installed RC2.5 supports only the 1080p RGB option. Keep Auto or Adaptive 4:2:2 for everyday use. Neither RGB option persists an EDID or enables a service at boot.

The wide mode reuses the paired host, v3 generation and 203-byte mask. The RGB grid has 36 × 45 blocks at 2304 × 1440. Auto can distinguish this from v2 Adaptive 4:2:2 at identical dimensions. Metal reconstructs matching tiles and uses base chroma on the rest. The percentage of frames with any detail is not a measure of tile coverage. Both HEVC tracks are lossy. See [live measurements and limitations](../../research/rm10-612/rc2/RGB-RESULTS.md).

## Prizma 0.12

Prizma is an independent macOS client. The host application remains RM10 HDMI. The old directory name in this checkout is kept for the benchmark scripts. On first use, Prizma imports only the connection and video preferences of local.rackside.Native. New settings stay under local.mindw0rk.Prizma. If the new per-host profile is absent, the app reads the original local certificate and key in place. Keep that Application Support directory. A network filter may need a new rule for the new executable.

Choose **Режим цвета → Adaptive 4:4:4 · RGB** before connecting or in the **⌘I** panel while using 2304 × 1440. Confirm the temporary HDMI switch. Prizma asks the paired server about availability and uses strict noninteractive SSH with a trusted host key to start the [one-session RGB service](../../research/rm10-612/rc2/RGB.md). RC2.5 requires a disconnected loop-out, the qualified SDR source and a saved 2304 × 1440 DVBM profile with Adaptive 4:2:2. The temporary session requests 1920 × 1080 at 60 Hz. A display change may disrupt a remote desktop.

Select Adaptive 4:2:2 in the panel to disconnect RGB, wait for the original DVBM profile and reconnect. Closing RGB also restores the regular profile. Auto, base 4:2:0 and ⌘9 control local processing. A percentage describes frames using any color detail. The second encoder covers only stable blocks. Neither the label nor a high percentage proves exact color reproduction. The client never writes the temporary 1080p EDID to the normal profile.

## Native 0.11 (historical)

The AppKit home panel saves settings in local.rackside.Native. **Проверить** uses the existing client identity to check the server pin, RM10 HDMI application and current viewer status without starting a stream. The presets change only the HEVC target and local frame cadence. Maximum requests 60 Mbit/s at 60 FPS, Balanced requests 30 at 60 and Economy requests 10 at 30. Manual rates are 10–60 in steps of 10. A server cap or VBR may lower the actual payload rate.

**HDMI** defaults to Auto. That leaves the source untouched and uses the dimensions decoded from the SPS for Metal and pointer coordinates. The initial Moonlight request in Auto stays at 2304 × 1440. The four explicit modes are 2304 × 1440, 1920 × 1200, 2560 × 1440 and 1920 × 1080. On Connect, explicit selection requires preconfigured root key authentication and a trusted host entry for /usr/bin/ssh. The app checks paired HTTPS first, runs SSH in batch mode and refuses unknown hosts. A change requires confirmation and persists globally on the RM10. It can interrupt the host display and VDI. The profile and session are rechecked before applying the change through the board controller. Only an explicit refusal due to busy capture before any write is retried, within a 16 s retry window. A viewer, a different profile or an ambiguous error stops the operation. After a hotplug, verify the new signal before launch. Returning to a previous mode also requires confirmation.

**Сеанс → Панель сеанса (⌘I)** shows the current frame rate, received HEVC payload rate, control-channel RTT and mean time from a complete HEVC access unit on the Mac to Metal presentation. Missing presentation timestamps yield a GPU rate and no presentation time. These measurements omit HDMI capture and encoding. The GPU-only fullscreen layout is restored when hiding the panel in the surface experiment. **⌘1–4** select 60, 30, 20 and 15 FPS on the Mac. The server requires 60 FPS. Every picture is decoded and advances chroma history. The gate selects which picture numbers can reach the renderer. The bitrate selector in this panel changes the next connection. **⌘K** toggles mouse and keyboard forwarding and saves the local choice. The automatic fullscreen option returns the window on disconnect.

**Цвет на Mac** selects automatic, base 4:2:0, Adaptive 4:2:2 or experimental Adaptive 4:4:4. **⌘9** toggles the local adaptive layer. Automatic accepts the matching format when available. 4:2:2 uses the 2304 × 1440 DVBM path. The 1920 × 1080 4:4:4 option requires the [separate RGB888 sender](../../research/rm10-612/dual444/README.md). Selecting a mode never starts that sender. Normal 1080p and the two other HDMI sizes display 4:2:0. The HUD reports actual frame coverage. An absent or malformed suffix and an unavailable generation use base color.

[Chroma444.m](Chroma444.m) reuses the v3 wire parser and hardware-only auxiliary decoder. It holds at most one pending decode and one cached generation. Each picture carries its own 128-byte mask, covering 30 × 34 tiles. [Video.metal](Video.metal) reconstructs vertical and horizontal chroma directly from the two NV12 surfaces, saturating after each axis. No intermediate full-frame RG8 image is allocated. The residuals have already undergone lossy HEVC coding. Exact agreement with join4 checks the reconstruction math alone.

## Native 0.10

Select **Prizma → Показ кадров → Прогноз Metal · 0.10** before connecting to opt into the experimental presenter. **Сразу · 0.4** remains the default. Both use two drawables, the same 4:2:2 renderer and an identical display-rate hint. The hint callback never schedules a predicted frame. No framebuffer timestamp polling is involved.

[PresentPredictor.h](PresentPredictor.h) estimates the next display from confirmed Metal presentation times. It requires two consecutive intervals within 1.1 ms and an acknowledgment for the preceding submission. The last interval has 25% weight after warm-up. Only a narrow band of spare time qualifies for a delayed call. Once submitted, the GPU can start immediately. The serial renderer waits for scheduling before calling the drawable's present method, preserving submission order. It asks the OS to wait at most 650 µs in the normal case. After repeated long waits near 60 fps it can try the midpoint between presentations with up to 2.2 ms of requested delay. The midpoint is an experiment, not evidence of a panel refresh. The thread may resume late. A missed target triggers eight feedback events of backoff. Stale or missing feedback bypasses the timer.

[Offline comparison and trace format](offline/README.md). For a history-only check with prior 0.4 recordings use

```sh
clang -std=c11 -O2 tests/replay-predict.c -o /tmp/replay-predict
python3 -IB tests/replay-predict.py /tmp/replay-predict /path/to/*-fixed.rows
```

Replay approximates the decision time with Q and delivers P at p. It cannot estimate the change in latency caused by a different present call.

## Native 0.8

Select **Prizma → Показ кадров → Резервный буфер · 0.8** before
connecting to try temporary drawable capacity. Immediate 0.4 is the default.
Both modes render immediately, use a single pending decoded frame and
keep the standard 0.4 window layout. The GPU work and chroma path are identical.

[DrawableBudget.h](DrawableBudget.h) checks the measured duration of
`nextDrawable` on the serial render queue. It requests a short increase
of `maximumDrawableCount` only after two consecutive stalls at normal input
cadence. AppKit applies changes asynchronously. The render queue reads back
the acknowledged limit before any further request. A bounded window,
presentation feedback and a cooldown limit backpressure. No redraws are generated.
The [offline benchmark](offline/README.md) includes both recorded arrival
patterns and separate burst and buffer pressure controls. Synthetic buffer
retention is compiled exclusively into the benchmark.

## Native 0.7

Select **Prizma → Показ кадров → Полный экран Metal · 0.7**
before connecting and press ⌃⌘F during a session. In a native full-screen
Space the opaque Metal view becomes the entire window content. Returning
to windowed mode or ending the session restores the original container,
toolbar and input mapping. The aspect-fit image and pointer share the same
bounds. Both modes reuse the 0.4 immediate renderer and the source resolution.

The [full-screen benchmark](offline/README.md) compares both layouts within
one AppKit Space. Apple describes [direct-to-display eligibility](https://developer.apple.com/documentation/metal/managing-your-game-window-for-metal-in-macos).
Check the actual path with Metal HUD separately from latency tests.

## Native 0.6

Choose **Prizma → Показ кадров** before connecting. **Display Link · 0.6**
uses a dedicated CAMetalDisplayLink run loop. **Display Link + VSync · 0.6**
also enables layer display synchronization. **Сразу · 0.4** remains the
default. The session choice is independent of the ⌘9 chroma switch.

Each update supplies one drawable, a submission deadline and an estimated
presentation time. A decoder wake-up can still provide a picture during an
open update. No polling loop, duplicate pictures or extra decode queue are
needed. The worker commits the GPU work and calls present on the provided
drawable. Each callback owns at most one frame. The offline benchmark logs
the predicted time separately from the actual presentedTime. See the
[benchmark instructions](offline/README.md) and Apple's documentation for
[submission timing](https://developer.apple.com/documentation/quartzcore/cametaldisplaylink/update/targettimestamp)
and [frame latency](https://developer.apple.com/documentation/quartzcore/cametaldisplaylink/preferredframelatency).

## Native 0.5

The earlier choices are adaptive presentation (0.5), immediate submission (0.4) and the baseline renderer (0.3). The interactive default is **Сразу · 0.4**. The fixed path had a lower median and p95 in the full-size replay. The
adaptive path is experimental, especially in full-screen sessions. The choice lasts until the app exits. Headless measurements use
adaptive pacing by default. The standalone player sets the policy explicitly.
The separate ⌘9 control still applies only to Adaptive 4:2:2.

For 59.94 fps video, the adaptive policy tracks arrival jitter and Metal
presentation feedback. During bursts it can submit the presentation from
the GPU completion handler. A one-frame recovery window avoids rapid
changes. If a deferred picture is still outstanding at the next decision,
or three successive decisions request GPU completion, the policy falls
back to 0.4 until 12 consecutive observations are clear. This bounds
feedback loops without waiting to receive or decode new pictures.
A gap in frame IDs or a long pause resets the history. The render
queue never sleeps to match an estimated arrival. The two drawable slots
and existing latest-picture limit stay in effect. See
[offline replay and timing definitions](offline/README.md).

## Native 0.4

The new Metal path reuses the current frame's texture wrappers on the next
eligible comparison. It keeps at most one previous frame and one auxiliary
surface. Mask buffers return to a small pool when both the GPU and Metal
presentation handlers have released them. The 120 Hz request stays in
place. Select **Сразу · 0.4** to compare this path with adaptive pacing.

See the [offline benchmark](offline/README.md) for the independent player,
measurement definitions and local replay commands.

## Native 0.3

The client presents the latest decoded picture immediately. During viewing it requests latency-critical scheduling and, on a high refresh panel, a display link up to 120 Hz. Video output still follows the source at about 60 frames/s. The display link does not duplicate video. The build uses an isolated copy of the pinned Moonlight sources to omit the two mouse events otherwise sent at startup. It keeps normal user input.

## Build

Use macOS on arm64 with Xcode command line tools, CMake, Git and Homebrew OpenSSL 3. The default target is the host OS major version. The local ad hoc build is intended for testing on that Mac. No signing identities, keys or client profiles are bundled.

```sh
cd src/rackside-native
export OUT="$HOME/Library/Caches/local.mindw0rk.Prizma/build"
./build.sh
export ML_CLIENT="$OUT/moonlight-common-c"
export EXE="$OUT/Prizma.app/Contents/MacOS/Prizma"
open "$OUT/Prizma.app"
```

An existing pinned checkout can be selected by exporting ML_CLIENT **before** building. The app uses local settings under local.mindw0rk.Prizma. Enter the RM10 private IPv4 address and click **Подключиться**. For a new profile, enter the PIN on the RM10 before continuing. A fresh identity lives in the per-host directory under ~/Library/Application Support/Prizma. Existing paired measurement directories can be referenced read-only by an explicit host-to-directory mapping in the PairedProfiles defaults dictionary. Only uid, mac.crt, mac.key and server.pem are read. Never put a profile in this repo. The --check mode below only reads authenticated server information and the app list.

- **⌘9** toggles the local adaptive layer. The host can continue sending residuals. The percentage in the window counts rendered frames with color detail, not the fraction of image area.
- **⌃⌘F** enters and leaves fullscreen. **⌘D** disconnects. **⌘Q** quits.
- Mouse coordinates are absolute. Physical keys use the host layout. Command stays local. Unchecking **Ввод** mutes both keyboard and mouse. Focus loss releases held keys and buttons.
- **GPU** designates the processing rate when Metal presentation callbacks are unavailable. No display latency is inferred.

## Checks

The local fixtures require Python 3, OpenSSL and FFmpeg with hevc_videotoolbox. Run from this directory with the above variables. The loopback fixture uses temporary certificates, an isolated server and input doubles. The grid fixture checks actual GPU completion and tile counts. The shared smoke test writes numeric pattern.rows in the selected temporary directory.

```sh
adapters=../../research/rm10-612/dual422
clang -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined tests/drawable.c -o "$OUT/drawable"
"$OUT/drawable"
clang -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined tests/pacing.c -o "$OUT/pacing"
"$OUT/pacing"
python3 -IB offline/test_benchmark.py
clang -O1 -g -fsanitize=address,undefined tests/annex.c -o "$OUT/annex"
"$OUT/annex"
clang -O3 -fobjc-arc -I"$adapters" tests/MetalCheck.m -framework Metal -framework Foundation -o "$OUT/metalcheck"
"$OUT/metalcheck"
python3 -IB tests/check.py
python3 -IB tests/grid.py "$EXE"
python3 -IB tests/modes.py "$EXE"
bash tests/ui.sh
clang -O3 -fobjc-arc tests/Metal444.m -framework Metal -framework Foundation -o "$OUT/metal444"
"$OUT/metal444"
smoke444="$PWD/../../research/rm10-612/dual444/smoke.py"
(cd "$OUT" && RM10_INDICATOR=1 python3 -IB "$smoke444")
smoke="$PWD/../../research/rm10-612/dual422/enhanced/smoke_app.py"
(cd "$OUT" && python3 -IB "$smoke")
"$EXE" --check
```

For a synthetic replay on the active display, run `python3 -IB tests/compare.py "$EXE" "$OUT/replay"` with an unused output directory. Optionally add `--old /path/to/0.1/executable`. This writes numeric rows and shows a small solid indicator. Hardware display sleep prevents presentation timing. The indicator uses a separate output pass. It measures compositor scheduling on this Mac, with no display of input pixels.

For the matched 0.1 vs 0.2 test, set OLD to the previous executable and use a new directory. Both windows stay masked and only GPU completion times are compared.

```sh
python3 -IB tests/compare.py "$EXE" "$OUT/paired" --old "$OLD" --masked
```

To repeat the local presentation experiments, set RM10_PACE for the measurement child. The modes are base (0.2 timing), activity (latency-critical activity only), hint (CADisplayLink only), both (0.3 viewing default), metal (CAMetalDisplayLink delegate), commit (direct present after commit) and triple (three drawables). The interactive client ignores the variable. H rows measure callback cadence. P measures actual presentations of the solid test panel. They have different rates. The panel requires an awake, visible Mac desktop. For a matched replay, pass --old with the previous binary and keep the panel enabled.

Only measurement mode reads RM10_INDICATOR=1 (solid panel), RM10_SYNC=1 (display sync), RM10_CPU=1 (CPU reference), or RM10_COMPUTE=1 (compute comparator). V encodes GPU eligibility, indicator, sync and vertex mode in bits 0 through 3. M encodes suffix NAL present, generation parsed, in-place assembly and enabled state in bits 0 through 3. D records decoder readiness. B and G provide the final tile count and GPU completion. The real application uses the vertex path when available and disables forced display sync.

For a live comparison reserve the HDMI session first. From a private analysis directory containing build/private and build/probe.dylib built with RM10_METAL_PIPE=1, run each command with a fresh label. The probe and private pairing are described in [the measurement protocol](../../research/rm10-612/dual422/enhanced/README.md).

```sh
python3 -IB "$SRC/bench.py" live "$RM10_HOST" nativea23 "$EXE" --pipe
python3 -IB "$SRC/bench.py" live "$RM10_HOST" enhanceda23 "$ENHANCED" --pipe
python3 -IB "$SRC/bench.py" live "$RM10_HOST" enhancedb23 "$ENHANCED" --pipe
python3 -IB "$SRC/bench.py" live "$RM10_HOST" nativeb23 "$EXE" --pipe
python3 -IB "$SRC/bench.py" report nativea23 enhanceda23 enhancedb23 nativeb23
```

SRC is the absolute path to src/rackside-native. ENHANCED is the instrumented Moonlight RM10 executable. The pipe mode uses a common external receiver. Omit --pipe for both clients to compare their own network stacks after granting local network access. Never combine the two methods. By default a live run lasts 15 seconds and the analyzer measures a 10-second window beginning two seconds after the first decode unit. Use live --seconds 25 and report --seconds 20 for a longer capture. The analyzer rejects an incomplete window. CPU is percent of one core, measured from the child process Mach counters. Memory is median physical footprint and RSS. Both exclude the separate receiver. Host SOF correlation also needs synchronized device traces and metal_report.py.

See [direct UDP](DIRECT.md) and [the initial external receiver comparison](RESULTS.md) for the measured scope and remaining limitations.

### Recheck recorded decisions

For an offline series, set `SERIES` to a directory containing its numeric
rows. Check the scheduler independently with the original arrival, submit and
previous-presentation feedback observations. This checks the decisions only.
Testing physical presentation requires the player and a visible screen.

```sh
clang -std=c11 -Wall -Wextra -Werror -O2 tests/replay-pacing.c -o "$OUT/replay-pacing"
python3 -IB tests/replay-pacing.py "$OUT/replay-pacing" "$SERIES"/*-adaptive.rows
```
