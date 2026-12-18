# Adaptive 4:4:4 on RM10

For the current DMA-BUF sender, see [Prizma 0.13 and RC2.6](../rc2/RGB.md) and [measurements](../rc2/RGB-RESULTS.md). Use the test page with the query `?mode=wide` for 2304 × 1440 at 1:1. The default is 1920 × 1080. Only 1080p supports the historical six-pixel pointer diagnostic.

## Original RC2.4 experiment

This directory contains a reversible 1920×1080p60 SDR lab experiment. The installed firmware still uses 2304×1440 UYVY, ISP and DVBM. None of this code changes the default firmware, EDID or client. Start with [RGB capture prerequisites](../rgb888/README.md). A kernel crash can require physical access. Loading the companion can leave the out-of-tree-module taint until reboot.

## Capture and encoding

The fullscreen [chart](chart-sync.html) has a unique row number and a seven-bit animation counter on each edge. Both ends of every line must agree with the same frame. The 86-row horizontal bands stay constant. The bottom pattern alternates red and blue each pixel. The top changes between green and magenta every two pixels. A fragment of a pointer is enough to fail the strict test. The optional URL fragment `#still` freezes the counters for visual inspection only. Use the moving version for qualification.

The 1080p bridge test uses the measured 0x22 variant at B041 with one controlled TX relock per attempt. The register readback is 22 00 03 26 24. The former 152-byte displacement is never subtracted from live input. A 5760-byte RGB3 row fits the RKCIF pitch exactly. The change of TX profile and the capture scheduling changes were tested together. Their separate effects still need repeated controlled trials.

In the original stream mode a single V4L2 open covers validation and streaming. A dedicated thread recycles six DMA slots and offers only the latest complete frame to the encoder. Four NEON workers pack 8-bit BT.709 video-range samples into two NV12 layouts. The base uses the mean chroma per 2×2. The second layout carries horizontal differences in Y and vertical differences in UV. Double buffering overlaps preparation and the main MPP encode. RKCIF bypasses the ISP and DVBM. This path still uses CPU conversion.

The main VEPU511 context encodes HEVC Main at 30 Mbit/s VBR. The second uses independent HEVC IDRs at a nominal 20 Mbit/s VBR and at most two new submissions per second. The extra layer is lossy. A 64×32 block receives detail only while its packed residual matches the cached generation byte for byte. Changed tiles use ordinary 4:2:0 until a new detail frame is ready. The 30×34 grid has a 24-row tail. The v3 suffix SEI carries a generation, 128 mask bytes padded to 203 and optionally a detail access unit up to 114688 bytes. Existing v1 and v2 parsers ignore v3. New generations and periodic repeats carry independent detail. A missing generation or decoder failure leaves the base usable.

Moonlight receives one ordinary HEVC track over the paired connection. A second VideoToolbox decoder runs asynchronously. The client binds reconstructed full-size RG8 chroma to the correct base frame via a per-frame token and a generation check. The Metal renderer keeps its texture until GPU completion. The menu item **RM10 → Adaptive 4:4:4** or **⌥⌘9** changes local application of the layer. It does not alter server bandwidth. The lab app shares the RM10 bundle identifier and preferences. Quit the other RM10 app before manual use. The regular RC2.4 server does not send v3.

## Direct RGB DMA-BUF trials

The original `stream` command prepares both layouts on the CPU. For the same chart, authenticated client, rollback timer and fresh tmpfs staging described below, run one of the following instead.

| Board command | Main input | Optional color data |
|---|---|---|
| `sh run-on-board.sh dma` | Packed RGB888 | None |
| `sh run-on-board.sh dma444` | Same | Adaptive v3 with a second HEVC context |

Both require the 0x22 profile and a strict chart. The companion waits for eight seconds of stable timings after the module check. LT6911C can still revert during relock. A wrong readback aborts the run. Recheck service state, bridge, DVBM and USB after each trial. The desktop command does not enable direct RGB DMA.

For the standalone channel check, reserve VEPU511 and run `./sender dma-bars` as the non-root video user. Pipe its binary output to `python3 bars.py rgb` on the analysis machine with FFmpeg installed. Repeat with `dma-bars-bgr` and `bars.py bgr`. These two commands use generated data only. RC2.4 passed with normal RGB order. The explicit `RM10_MPP_ORDER=bgr` override on the board wrapper is for an encoder that passes the opposite mapping with the same RGB memory. Do not swap the source pixels.

Capture exports plane zero once per slot. MPP imports the same DMA-BUF and the sender checks the device, inode and bounds. Only tightly packed 5760-byte lines are accepted. The slot stays out of the V4L2 queue through CPU read synchronization, validation and a complete HEVC output with matching PTS. A failed check stops the trial. There is no NV12 staging of the main input. The diagnostic reads and optional NEON residual pass still access RGB. The second context uses a separate buffer. Compressed packets are copied for SEI insertion. Both hardware outputs are 4:2:0. DMA begins encoding after DQBUF so it cannot provide the mid-frame start used by ISP/DVBM.

Replay numeric traces from Python 3.11+ with `python3 dma_report.py RECORDS refa23=dvbm direct23=dma color23=dma444 refb23=dvbm`. Supply clock.txt, matching .ingress, .socket, .tail and build/*-0-live.metal files, plus .rows for DVBM and the rgb-dma, seen and frames summary lines in .metrics for RGB. Optional cpu.txt contains PID, board monotonic microseconds, ticks per second and user and system ticks of the sender. The report selects capture timestamps in [2,12) seconds from the first sent frame. Timestamps use the existing monotonic clock calibration and first GPU completion per frame. Arrays are median, p95 and maximum in milliseconds. The app receives assembled access units. Its byte counts exclude network overhead.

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

### Optional background NEON for 2304 × 1440

The [wide NEON experiment](chroma/README.md#wide-neon-sender-with-bounded-overrun-handling) provides a separate sender for the supervised RGB session and the corresponding HDMI measurement builds. It leaves the standard build unchanged.
