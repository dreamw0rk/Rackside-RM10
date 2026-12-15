# Adaptive 4:4:4 on RM10 RC2.4

This directory contains a reversible 1920×1080p60 SDR lab experiment. The installed firmware still uses 2304×1440 UYVY, ISP and DVBM. None of this code changes the default firmware, EDID or client. Start with [RGB capture prerequisites](../rgb888/README.md). A kernel crash can require physical access. Loading the companion can leave the out-of-tree-module taint until reboot.

## Capture and encoding

The fullscreen [chart](chart-sync.html) has a unique row number and a seven-bit animation counter on each edge. Both ends of every line must agree with the same frame. The 86-row horizontal bands stay constant. The bottom pattern alternates red and blue each pixel. The top changes between green and magenta every two pixels. A fragment of a pointer is enough to fail the strict test. The optional URL fragment `#still` freezes the counters for visual inspection only. Use the moving version for qualification.

The 1080p bridge test uses the measured 0x22 variant at B041 with one controlled TX relock per attempt. The register readback is 22 00 03 26 24. The former 152-byte displacement is never subtracted from live input. A 5760-byte RGB3 row fits the RKCIF pitch exactly. The change of TX profile and the capture scheduling changes were tested together. Their separate effects still need repeated controlled trials.

A single V4L2 open covers validation and streaming. A dedicated thread recycles six DMA slots and offers only the latest complete frame to the encoder. Four NEON workers pack 8-bit BT.709 video-range samples into two NV12 layouts. The base uses the mean chroma per 2×2. The second layout carries horizontal differences in Y and vertical differences in UV. Double buffering overlaps preparation and the main MPP encode. RKCIF bypasses the ISP and DVBM. This path still uses CPU conversion.

The main VEPU511 context encodes HEVC Main at 30 Mbit/s VBR. The second uses independent HEVC IDRs at a nominal 20 Mbit/s VBR and at most two new submissions per second. The extra layer is lossy. A 64×32 block receives detail only while its packed residual matches the cached generation byte for byte. Changed tiles use ordinary 4:2:0 until a new detail frame is ready. The 30×34 grid has a 24-row tail. The v3 suffix SEI carries a generation, 128 mask bytes padded to 203 and optionally a detail access unit up to 114688 bytes. Existing v1 and v2 parsers ignore v3. New generations and periodic repeats carry independent detail. A missing generation or decoder failure leaves the base usable.

Moonlight receives one ordinary HEVC track over the paired connection. A second VideoToolbox decoder runs asynchronously. The client binds reconstructed full-size RG8 chroma to the correct base frame via a per-frame token and a generation check. The Metal renderer keeps its texture until GPU completion. The menu item **RM10 → Adaptive 4:4:4** or **⌥⌘9** changes local application of the layer. It does not alter server bandwidth. The lab app shares the RM10 bundle identifier and preferences. Quit the other RM10 app before manual use. The regular RC2.4 server does not send v3.

## Local checks and build

Run the first command on an Apple Silicon Mac with Clang and Python 3.11 or later. The app build uses the [pinned Enhanced build](../dual422/enhanced/README.md) and a fresh output directory. The default build remains Adaptive 4:2:2.

```sh
bash check.sh
RM10_MAC_COLOR=444 bash ../dual422/enhanced/build-app.sh "$HOME/Developer/rm10-444-new"
```

Run `bash /absolute/path/to/dual444/build.sh` in an empty staging directory with ZIG, MPP_SRC and RM10_LIB set to the Zig compiler, Rockchip MPP checkout and matching board library directory. This builds grab, probe and sender. Supply the matching rm10_rgb.ko as documented in the RGB notes. Copy lab.py, chart.py and lt_read.py from rgb888 plus sync444.py and run-on-board.sh. Generate a manifest in the trusted staging directory.

```sh
shasum -a 256 grab probe sender rm10_rgb.ko lab.py chart.py lt_read.py sync444.py run-on-board.sh >manifest
```

## Bounded board tests

Use only the verified RC2.4 board, with all viewers disconnected, trusted paired clients, loop-out disconnected, an independent recovery connection and a local operator. Serve the chart with `python3 -B serve.py LAN_IP` for the source PC on the same private /24. Show it fullscreen at 100% independently of Citrix. Move the pointer to a large cell. The source must adopt 1080p60 on the temporary EDID change.

Stage a fresh root-owned directory /run/rm10-rgb-lab on tmpfs, mode 0711. Keep files root-owned, modes 0600 except for grab, probe and sender at 0755. Check the manifest against the trusted copy after staging. Run `sh run-on-board.sh probe` for a standalone 360-frame test, or `sh run-on-board.sh stream` for the paired, chart-only stream. Each action needs a fresh directory. The stream keeps the same RGB capture open. A separate 42 probe result denotes geometry only and fails standalone strict qualification. The historical six-pixel exception requires an exact match in the UYVY control. It is counted separately and cannot unlock desktop mode.

For live measurements start the already paired receiver on the moonlight-444-ready event within 12 seconds. From the existing private Moonlight test build use the following command with the app executable as EXE. The external receiver hands access units to the actual app via its video-only pipe. Do not copy paired key material into this repository.

```sh
python3 "$REPO/src/moonlight/test/run.py" "$BOARD" live --mbps 60 --external-receiver --enhanced "$EXE" --label four --seconds 13
python3 "$REPO/research/rm10-612/dual444/stats.py" build/four-0-live.metal
```

A separate `sh run-on-board.sh desktop` command explicitly enables a short stream of arbitrary HDMI content to a paired client. Only use it on a non-sensitive test desktop. It requires 30 consecutive strict chart frames and at least 15 counter changes in the same capture. After desktop-qualified the operator can switch away from the chart on the source. The session ends on a lease change, a DMA error, a broken capture sequence, abnormal frame cadence or the 15-second capture limit. Without the chart the pixel phase itself cannot be proven. This opt-in command has only been built and unit tested. It was added after the live test. The lab server does not run the regular input pipeline.

The supervisor restores the profile on exit and a separate timer retries restoration. Do not discard its markers until the timer and lab unit are inactive, the bridge and capture are UYVY 2304×1440, DVBM is ready, USB is configured and the temporary module, display override and copied pairing directory are gone. Failure can require manual recovery.

## Replay and timing

The non-root `sender baseline` and `sender replay` commands consume one aligned RGB3 frame on stdin and emit 180 little-endian length and IDR pairs followed by their access units. Both add the same 64-pixel motion patch for frames 60–119. Reserve the encoder for these tests. Use only a known test pattern. For the historical frame 22 fixture, rotate the file left by 152 bytes once before submitting it. The quality tool takes the original unrotated file and excludes the disturbed top 20 lines, last row and motion patch.

```sh
clang -O3 -fobjc-arc -I../dual422 quality.m -framework Metal -framework CoreVideo -framework CoreMedia -framework VideoToolbox -framework Foundation -o /tmp/rm10-quality
/tmp/rm10-quality "$ORIGINAL_FIXTURE" replay.loop
EXE="$EXE" python3 replay.py baseline.loop baseline.rows
EXE="$EXE" python3 replay.py replay.loop replay.rows
python3 stats.py baseline.rows replay.rows
```

R is app receipt, D is decoder completion including the color hook and G is GPU completion. Report local medians and inclusive p95 after the first ten frame numbers. Playback startup can bunch submissions. Do not infer display cadence from a local replay, or subtract host and client clock values. GPU completion excludes physical scanout. Sender age is sampled every 30th job from its V4L2 buffer timestamp to AU preparation, before the socket write.
