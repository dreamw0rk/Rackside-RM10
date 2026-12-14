# Direct Hybrid 2.1.2 on the RM10

A test build for OS 0.27.0. Select **System → Video mode → Direct Hybrid** over HTTPS. The stream title shows the active codec. H.264 Direct, MJPEG and Janus remain available. This mode uses the same authenticated /api/media/ws endpoint, canvas, orientation and pointer geometry as Direct AVC. No extra listener, login flow or client extension is required.

The test runs from /run until reboot. It is packaged separately from release images. Use an authenticated SSH connection to apply or remove it. Applying and removing restart kvmd and kvmd-media and briefly interrupt viewers. Reload the KVM page following either action. Selecting Hybrid stores the ordinary browser preference as media plus a separate Hybrid preference. The unmodified client can still select Direct AVC after a reboot.

## Input and refresh

**System → Keyboard & mouse settings → Mouse polling** controls the browser send interval in milliseconds. The overlay defaults to 4 ms and accepts 1–100 ms. It stores a separate per-browser setting so the original slider keeps its value. Absolute positioning uses `pointerrawupdate` when events arrive, with `mousemove` as a fallback. Pointer lock continues to use `mousemove`. The handler flushes pending motion before a button and discards pending motion on a socket or mode change. USB HID descriptors are unchanged.

The default uStreamer request for conventional AVC and JPEG is 60 FPS. Hybrid reads the separate raw sink. It scans both planes for exact changes and skips motion search for small updates. Vertical CopyRect keeps inexpensive scrolling in NV12. Sustained expensive updates trigger HEVC even in a small panel. Identical frames are suppressed after settling.

### Viewer controls

While Hybrid is active, the **Direct Hybrid 2.1.2** row appears under **System → Video mode**. **Crosshair** and **Local arrow** use the OS cursor in absolute mode. **Mouse settings** respects the existing dot or hidden pointer preference. HDMI may contain a second cursor. Relative mouse mode uses pointer lock as before.

**Smooth** is the default display policy. It can keep two decoded HEVC frames when they arrive together. If both are pending and the first has waited more than 21 ms, only the newest is drawn. A lone frame always draws on the next repaint. **Latest** retains only the newest decoded frame. The selection is local to this browser. The cursor and exact mode always use the latest state.

**Live stats** shows canvas draws per second, received video messages per second and discarded pending frames. The last drawn frame shows the V4L2 capture interval, wait for the capture worker, native encoding, and time through the local media service up to send. The last two client measurements cover decoding and the wait through the canvas draw call. WebSocket RTT is a separate ping round trip. The device and client clocks are independent. No end-to-end latency or physical display scanout is inferred. Stage counters saturate at 65.535 ms.

## Build

On Apple Silicon follow the [native codec setup](../../research/nv12/stream/README.md). Set ZIG, MPP_SRC and ZSTD_SRC to the specified tools and sources. Also set KVMD_SRC to the unpacked [upstream source](https://github.com/pikvm/kvmd/tree/8cde212d5dc7692154f24fa20d856ad186fbc44f) using absolute paths. build.sh checks the four pinned upstream files before applying the line-based patch. Output under build/ is ignored by Git. Build from trusted sources on a private machine.

Set USTREAMER_SRC to the clean, unpatched [uStreamer source](https://github.com/pikvm/ustreamer/tree/922590b3bd40f5db9e60389f257a78c6ebaddfe8). The capture build applies the repository's Rockchip patches and verifies stream.c before adding the Hybrid worker. For the Apple Silicon cross-build use Homebrew libevent 2.1 and jpeg-turbo with libjpeg ABI 8. JPEG_INCLUDE and EVENT_INCLUDE can override the header locations. RM10_LIB must contain matching AArch64 shared libraries from the trusted target. Keep them out of Git.

```sh
export RM10_LIB=$(mktemp -d)
ssh -T -oStrictHostKeyChecking=yes -oUserKnownHostsFile="$pins" -i "$key" "root@$device" \
    'cd /usr/lib && tar -chf - libevent.so libevent_pthreads.so librockchip_mpp.so libjpeg.so libbsd.so.0 libsystemd.so libz.so' | tar -xf - -C "$RM10_LIB"
./build.sh
python3 -B deploy.py "$device" check --identity "$key" --known-hosts "$pins"
python3 -B deploy.py "$device" apply --identity "$key" --known-hosts "$pins"
# To remove before reboot
python3 -B deploy.py "$device" remove --identity "$key" --known-hosts "$pins"
```

The installer verifies device family, version, original browser assets, platform config and services. It places a private-group encoded Hybrid sink beside the existing AVC and JPEG sinks and bind-mounts the patched media package, browser modules and platform configuration from RAM. A runtime systemd drop-in gives the unprivileged media process the video group, with a device allowlist for MPP, render and DMA buffers. The installer restores the originals on a failed service startup. Reboot also clears these mounts and runtime settings. No boot image, user credentials or authentication rules are changed.

## How frames travel

- One uStreamer capture worker serves all Hybrid viewers. It holds the V4L2 buffer reference until MPP returns. ARM NEON compares both planes and saves the reference during the same pass. In sustained motion the classifier reads only selected lines and MPP imports the capture DMA-BUF. Padded data or a rejected import uses the packed copy path. The existing H.264 encoder remains available to other clients. The encoder and browser accept even dimensions from 128×128 to 2560×1440 with width divisible by 16. The HEVC encoder requests 60 fps through QHD. The attached HDMI source still supplied 1080p60 during these tests.
- A full lossless key starts each exact interval. Ordinary deltas carry changed 32×32 tiles with Zstandard, XOR or motion copies. The browser uses a WebAssembly build of the native decoder. It checks sequence and CRC before presenting an NV12 VideoFrame. An identical picture generates no additional video packet. WebSocket heartbeats continue.
- Two changes affecting at least 6% of samples less than 1/42 s apart can switch to H.265 if CopyRect fails. Smaller windows have a separate trigger. For a delta spanning at least 16 tiles and 48 packed rows, a payload of 12 KiB for tiles or 48 KiB for CopyRect opens a 110 ms window. An encode over 16.67 ms also opens the window after one ordinary delta or two consecutive slow updates. If the next sample changes at least 0.7%, start HEVC early, before a full snapshot on packed DMA input. A single key or a tiny cursor change cannot arm the trigger. MPP uses HEVC Main with a 20 Mbit/s VBR target. H.264 sliders control the original AVC path.
- After the motion score stays below 0.4% for 96 ms, the next source frame becomes an independent lossless key. A generation counter rejects delayed HEVC outputs. A key or mode switch invalidates pending frames. NV12 always keeps the newest frame. Exactness applies to captured 4:2:0 bytes before browser color conversion.
- The media handshake advertises video.hybrid version 2. Reload older viewers to fetch the new JS and WASM. The new decoder also accepts version 1. The start event uses type video and format hybrid. A binary message contains byte 1, a key flag, then N plus NVT3 or H plus a HEVC Annex B access unit. An exclamation mark marks encoder failure. A one-byte request with value 1 requests a new reference. The two-packet per-viewer queue discards dependent updates after overflow until a fresh key.
- WebCodecs, HEVC and WebAssembly are required. A missing decoder, an encoder error or a failed recovery selects Direct H.264. The UI reports the mode in the stream title at roughly one-second intervals. Short bursts may switch between reports.

- The local sink named `kvmd::hybrid2::raw` uses the existing raw allocation size and a private DHY2 format. Only encoded data crosses it. A little-endian 32-bit serial and a one-byte DMA import flag precede the codec marker. Local idle pulses use the same serial without a video body. A missed delta invalidates the chain and requests a key. Old keys in the slot at startup are ignored after 60 ms.
- Clients that request `timing: 2` receive type 2, key, import flag, then four little-endian uint16 durations in microseconds before the original codec marker. Other clients keep type 1. New keys reset the HEVC generation. Slow clients get a fresh reference instead of a corrupt delta chain.

### Exact encoding in 2.1

The capture worker and two persistent helpers each process a disjoint stripe. Each lane tracks the rows where its older buffer slot needs updating. CRC32 values for unchanged groups of 16 packed rows survive between updates. The final checksum combines those groups and the short tail. A full snapshot after HEVC restores the entire reference. Thread creation failure runs that lane inline. The WASM decoder uses slicing-by-8 CRC32 over every reconstructed frame.

Full keys contain either a single Zstandard frame or three frames with known output sizes. Each of the first two contains `floor(height / 32) × 16` packed rows. The last contains the remaining Y and UV bytes. The key length, individual frame sizes, trailing data, packet CRC, sequence and reconstructed CRC are checked.

A vertical offset vote in the range ±256 luma rows only proposes a copy. All reused bytes of Y and UV must match the immutable previous frame. Chroma may use either neighbouring UV row for odd displacements. If too little data can be reused, the ordinary tile and HEVC decision applies. The NVT3 delta marker is one changed item with one copy. The decompressed payload starts with little-endian 65535, 65534 and a sequence of five-uint16 records (source row, target row, x, width in bytes, row count). Y and UV occupy consecutive rows. Source 65535 is followed by literal bytes. Records cannot overlap, cross planes or split a UV pair.

## Reproduce the tests

The --dma option uses immutable Linux DMA heap buffers on the RM10. Omit it to exercise the copy fallback. The paced test runs five scenarios for three seconds each at 60 Hz. They cover small pointer moves, vertical scrolling, partial scrolling with a pointer outside the panel, a high-detail version of that panel and full-frame motion. It cycles 12 precomputed frames, skips stale inputs and checks all emitted NV12 packets byte for byte after timing. The output covers the encoder only. The mouse test drives the real browser handler with synthetic events and counts calls into a local socket stub. It also verifies the last position, fallback movement, button ordering and cancellation on reconnect. These tests do not measure end-to-end latency.

```sh
python3 -B tests/test_bridge.py
node tests/pacing.mjs
python3 -B tests/run_replay.py "$device" "$frame" --dma --paced --identity "$key" --known-hosts "$pins"
python3 -B tests/run_replay.py "$device" "$frame" --dma --paced --qhd --identity "$key" --known-hosts "$pins"
HYBRID_BUILD="$PWD/build" KVMD_SRC="$KVMD_SRC" node tests/mouse.cjs
```

The replay starts with the [desktop benchmark](../../research/nv12/stream/README.md), changes full-screen brightness for 60 frames, then holds for 60. The first 300 frames can be compared to the previous tests. Treat the input frame and resulting binary as private screen data. The wrapper runs the hardware test as kvmd without restarting the live services. The browser test uses the built client, upstream KVM markup and captured packets with a local simulated WebSocket. It needs Playwright and Chrome.

```sh
umask 077
out=$(mktemp -d)
python3 -B tests/run_replay.py "$device" "$frame" --dma --identity "$key" --known-hosts "$pins" > "$out/replay.bin"
python3 -B tests/verify.py "$frame" "$out/replay.bin"
HYBRID_BUILD="$PWD/build" REPLAY_FILE="$out/replay.bin" KVMD_SRC="$KVMD_SRC" node tests/browser.cjs
```

For a compact 67-frame QHD replay, add `--qhd` to both Python commands above. The browser test infers geometry from the first key. The two test planes repeat independently to fill 2560×1440. Neither replay changes HDMI. Timing uses a 60 Hz schedule in paced mode and synthetic 30 Hz timestamps for deterministic transition and quality checks.

The optional live test below needs the RAM build and a KVM viewer connected. It receives packets in memory on the board, checks CRC, requests a key, then verifies an AVC key on a separate session. It prints only counters. Other Hybrid clients may see an additional refresh.

```sh
ssh -T -oStrictHostKeyChecking=yes -oUserKnownHostsFile="$pins" -i "$key" "root@$device" \
    python3 -I -B - 20 < tests/probe.py
```

## Local image

After building the bundle, use OpenSSL and SquashFS Tools 4.7.5 on PATH. Provide the unmodified RM10 0.27.0 image and the matching signed release manifest. Use an empty output name.

```sh
python3 -B build-image.py "$base" "$manifest" "$signature" "$out/hybrid.squashfs" --scratch "$out"
(cd "$out" && shasum -a 256 -c hybrid.squashfs.sha256)
```

This repacks the authenticated stock root filesystem with the runtime files from the local build. It verifies the signed input and embedded kernel, keeps the original boot image, display daemon, public keys and access policy, and compares every unpacked entry against the intended tree. The native worker handles encoding, so the image omits RAM-only test libraries and the media service device override. The output is unsigned. The stock signature only authenticates the base. No update, signing or flash operation runs here. The optional QHD EDID source change described in [lt86102d](../lt86102d/README.md) is separate from this image.
