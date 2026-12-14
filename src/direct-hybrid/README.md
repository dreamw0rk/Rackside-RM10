# Direct Hybrid on the RM10

A test build for OS 0.27.0. Select **System → Video mode → Direct Hybrid** over HTTPS. The stream title shows the active codec. H.264 Direct, MJPEG and Janus remain available. This mode uses the same authenticated /api/media/ws endpoint, canvas, orientation and pointer geometry as Direct AVC. No extra listener, login flow or client extension is required.

The test runs from /run until reboot. It is packaged separately from release images. Use an authenticated SSH connection to apply or remove it. Applying and removing restart kvmd and kvmd-media and briefly interrupt viewers. Reload the KVM page following either action. Selecting Hybrid stores the ordinary browser preference as media plus a separate Hybrid preference. The unmodified client can still select Direct AVC after a reboot.

## Input and refresh

**System → Keyboard & mouse settings → Mouse polling** controls the browser send interval in milliseconds. The overlay defaults to 4 ms and accepts 1–100 ms. It stores a separate per-browser setting so the original slider keeps its value. Absolute positioning uses `pointerrawupdate` when events arrive, with `mousemove` as a fallback. Pointer lock continues to use `mousemove`. The handler flushes pending motion before a button and discards pending motion on a socket or mode change. USB HID descriptors are unchanged.

The default uStreamer request for conventional AVC and JPEG is 60 FPS. Hybrid reads the separate raw sink. It scans both planes in row order, tracks changed tiles and skips the motion search on small updates. A higher update rate can trigger the existing HEVC threshold during scrolling. Identical frames are suppressed after settling.

## Build

On Apple Silicon follow the [native codec setup](../../research/nv12/stream/README.md). Set ZIG, MPP_SRC and ZSTD_SRC to the specified tools and sources. Also set KVMD_SRC to the unpacked [upstream source](https://github.com/pikvm/kvmd/tree/8cde212d5dc7692154f24fa20d856ad186fbc44f) using absolute paths. build.sh checks the four pinned upstream files before applying the line-based patch. Output under build/ is ignored by Git. Build from trusted sources on a private machine.

```sh
./build.sh
python3 -B deploy.py "$device" check --identity "$key" --known-hosts "$pins"
python3 -B deploy.py "$device" apply --identity "$key" --known-hosts "$pins"
# To remove before reboot
python3 -B deploy.py "$device" remove --identity "$key" --known-hosts "$pins"
```

The installer verifies device family, version, original browser assets, platform config and services. It places a private-group NV12 sink beside the existing AVC and JPEG sinks and bind-mounts the patched media package, browser modules and platform configuration from RAM. A runtime systemd drop-in gives the unprivileged media process the video group, with a device allowlist for MPP, render and DMA buffers. The installer restores the originals on a failed service startup. Reboot also clears these mounts and runtime settings. No boot image, user credentials or authentication rules are changed.

## How frames travel

- One worker serves all Hybrid viewers. The source is the packed NV12 buffer from uStreamer. The existing H.264 encoder remains available to other clients. One handled geometry is 1920×1080. Dimensions must be even, width divisible by 16, up to 1920×1080.
- The default sends a complete exact key then only changed 32×32 tiles with Zstandard, XOR or motion copies. The browser uses a WebAssembly build of the native decoder. It checks sequence and CRC before presenting an NV12 VideoFrame. An identical picture generates no additional video packet. WebSocket heartbeats continue.
- Sampled changes over at least 6% of the picture across successive updates make a HEVC switch eligible. The default switches for fast updates less than 1/42 s apart or two successive motion deltas over 36 KiB. These are prototype settings. MPP uses HEVC Main at a fixed VBR target of 20 Mbit/s. The H.264 sliders control the original AVC path.
- When motion falls below 3% for at least 220 ms, the next source frame becomes an independent lossless key. A generation counter rejects delayed HEVC outputs. Only the last pending frame is kept for the next canvas repaint. Exactness applies to captured 4:2:0 bytes before browser color conversion.
- The media handshake advertises video.hybrid version 1. The start event uses type video and format hybrid. A binary message contains byte 1, a key flag, then N plus NVT3 or H plus a HEVC Annex B access unit. An exclamation mark marks encoder failure. A one-byte request with value 1 requests a new reference. The four-packet per-viewer queue discards dependent updates after overflow until a fresh key.
- WebCodecs, HEVC and WebAssembly are required. A missing decoder, an encoder error or a failed recovery selects Direct H.264. The UI reports the mode in the stream title at roughly one-second intervals. Short bursts may switch between reports.

## Reproduce the tests

The optional paced test runs each scenario for three seconds at 60 Hz. It cycles 12 precomputed frames, skips stale inputs and includes one copy of each source frame. The output covers the encoder only. The mouse test drives the real browser handler with synthetic events and counts calls into a local socket stub. It also verifies the last position, fallback movement, button ordering and cancellation on reconnect. These tests do not measure end-to-end latency.

```sh
python3 -B tests/run_replay.py "$device" "$frame" --paced --identity "$key" --known-hosts "$pins"
HYBRID_BUILD="$PWD/build" KVMD_SRC="$KVMD_SRC" node tests/mouse.cjs
```

The replay starts with the [desktop benchmark](../../research/nv12/stream/README.md), changes full-screen brightness for 60 frames, then holds for 60. The first 300 frames can be compared to the previous tests. Treat the input frame and resulting binary as private screen data. The wrapper runs the hardware test as kvmd without restarting the live services. The browser test uses the built client, upstream KVM markup and captured packets with a local simulated WebSocket. It needs Playwright and Chrome.

```sh
umask 077
out=$(mktemp -d)
python3 -B tests/run_replay.py "$device" "$frame" --identity "$key" --known-hosts "$pins" > "$out/replay.bin"
python3 -B tests/verify.py "$frame" "$out/replay.bin"
HYBRID_BUILD="$PWD/build" REPLAY_FILE="$out/replay.bin" KVMD_SRC="$KVMD_SRC" node tests/browser.cjs
```

The optional live test below needs the RAM build and a KVM viewer connected. It receives packets in memory on the board, checks CRC, requests a key, then verifies an AVC key on a separate session. It prints only counters. Other Hybrid clients may see an additional refresh.

```sh
ssh -T -oStrictHostKeyChecking=yes -oUserKnownHostsFile="$pins" -i "$key" "root@$device" \
    python3 -I -B - 20 < tests/probe.py
```
