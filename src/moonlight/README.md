# Moonlight on Rackside RM10

> **Earlier prototype.** This code does not install the current Prizma Stream service on a new GL-RM10. Start with [board compatibility](../../docs/prizma/first-install.md) before trying any deployment steps.

> For the RC2.10.1 LAN service, front-panel pairing and optional HDMI control, see the [slot guide](../../research/rm10-612/SLOT.md) and [RM10 test notes](../../RM10.md). The deployment instructions below describe the earlier prototype.

This video, keyboard and mouse prototype pairs one Mac with a RAM-only service on a board already running the Direct Hybrid 2.1.2 overlay. It leaves the firmware and boot partition untouched. Use it on a trusted LAN.

## Opt-in HDMI audio in RC2.6

[Prizma 0.14](../rackside-native/README.md) can request HDMI sound for one authenticated launch with `prizmaaudio=1`. The server opens only the HDMI ALSA endpoint `hw:CARD=rockchiphdmiins,DEV=0` for live HDMI, stereo and negotiated audio encryption. A resume resets the opt-in flag. No new listener is used. Synthetic sources, older clients and unsupported formats keep receiving silence.

The optional capture thread reads S16_LE or S32_LE at 48 kHz without blocking, recovers from ALSA errors and retries unavailable endpoints after three seconds. The video worker never waits for audio. The audio-enabled candidate grants the existing kvmd service supplementary membership of the audio group. See [image assembly](../../research/rm10-612/rc2/RGB.md). Check encrypted playback from a controlled HDMI test tone before relying on it. Local validation covered the configuration gate, PCM conversion and the client Opus queue.

## Data path

* The modified uStreamer worker feeds NV12 DMA buffers directly to the existing Rockchip MPP encoder at 1920×1080, 1920×1200, 2304×1440 or 2560×1440, 60 Hz, HEVC Main 8-bit SDR 4:2:0. The Moonlight client selects the VBR target from 1 to 60 Mbit/s. An unspecified rate falls back to 20 Mbit/s. Hardware rate control determines the actual payload. Direct Hybrid retains its 20 Mbit/s setting outside a Moonlight session.
* A short-lived lease in /run switches the shared worker to continuous HEVC. The source atomically publishes a little-endian 32-bit target in kbit/s. The capture worker checks the new inode before using it. On authenticated resume, the patched transport reopens the media streams to accept the new RTSP parameters and refresh input geometry. A separate service holds a stream subscription through the local KVMD Unix socket while the authenticated live session holds its local connection. That service runs in a private network namespace with an empty capability bounding set. On disconnect the lease expires within 750 ms, the next Hybrid frame is an independent NV12 update, and KVMD can stop idle capture. Simultaneous Direct Hybrid viewers also receive HEVC while Moonlight is active.
* The transport runs as kvmd. It accepts already encoded Annex B access units through [Mooncrater 0.1.0](https://docs.rs/mooncrater/0.1.0/mooncrater/) ProtocolServer. No compositor or intermediate RGBA conversion. The frame channel drops stale references and requests IDR recovery under backpressure. An Opus silence track keeps audio negotiation alive by default. Gamepad forwarding remains unsupported.
* The transport is bound to the SSH destination. The peer must match the SSH source IP. The pinned build restricts TCP and stream peers, disables network PIN entry and discovery, requests encrypted video and requires HEVC 1080p60, 1200p60 or 1440p60 before starting the source. Pairing is separate from Rackside web authentication. PINs go over the pinned SSH connection. The synthetic comparison listener only runs in bench mode.
* This is a prototype with no security audit. The trusted computer's IP must remain stable. Use the Mac's local connection to the board, with no SSH proxy or forwarding. Session credentials on the board are ephemeral under /run. The client and benchmark credentials in build/private must stay local.

## Native HDMI transport

`run_board live` selects `--video direct`. The authenticated Rust session
binds a private Unix stream socket before publishing the lease. The socket
name includes the lease inode. Both endpoints check the peer UID. The C
capture worker writes the 13-byte local header and the borrowed MPP packet
with `sendmsg` before returning the packet to MPP. Rust reads a complete
access unit into its own buffer and uses the existing encrypted Mooncrater
transport. Socket copies, the Rust receive buffer and RTP packetization
remain. Video does not traverse Python. The KVMD subscription and the HID
bridge still use Python.

A short write must finish within the local 8 ms budget or the writer
closes the connection. The next connection requests an IDR. The reverse
stream carries keyframe requests. The browser's shared-memory copy is
made while uStreamer sees demand, including its client-expiry interval.
Capture can run with no memsink reader.

Use `run_board live --video python` for the previous bridge or the
older Python-based 6.12 slice protocol. The default direct backend sends whole
frames. The synthetic `bench` service retains its original Python source.
Reinstalling a live service interrupts viewing and preserves pairing.

### Packetizer and UDP backends

On AArch64 the video packetizer caches Moonlight's nanors parity
coefficients and evaluates each GF(256) product with two NEON nibble
lookups. Other targets retain fec-rs. The video path reuses up to four
buffers per pool with a 2 MiB per-buffer retention cap. It appends each
FEC block to the outgoing allocation. Dropping the owned batch after
UDP completion returns storage to the pool. This keeps RTP padding zeroed
and excluded IV/tag bytes outside parity calculations.

The live and bench deploy actions accept three `--udp` modes.

* `segments` (default) uses Linux sendmmsg with a UDP_SEGMENT control
  message on multi-shard entries. Entries respect both the kernel's
  advertised GSO limit and the IPv4 payload cap. A failed segmented
  send retries only the unsent suffix as individual datagrams.
* `mmsg` batches up to 32 distinct UDP datagrams per syscall.
* `gso` preserves the upstream quinn-udp sender. This mode also uses
  the new packetizer and pools. Use the earlier commit for a full baseline.

The video path retains the original encrypted Moonlight shard layout,
FEC ratio, sequence counters and frame numbering. The ARM64 Linux
`wire` example emits a synthetic packet corpus to stdout. Its SHA-256
on the original packetizer and the optimized version is
`35fe80c03da6f3602975fb85211836d3940ecb0487e9c295e5ac2ca77cc50b6b`.
In automatic mode the sender uses direct GSO batches on a full-rate LAN
(at least 55 Mbit/s, packet size above 1024, reported RTT below 10 ms
and no reported gaps). Larger frames alone do not trigger pacing.
Lower rates, VPN-sized packets and reports of congestion still enable
pacing. A short tail waits behind any prefix already scheduled in fq.

Run `cargo test --locked --example mmsg_check` to check the pacing
decisions and retry accounting. The Linux `mmsg_check` executable also
checks UDP ordering across batches on loopback. Run it in an isolated
network namespace with fq on loopback to exercise SO_TXTIME. Build
examples with the same Cargo target and environment as the server.

### Native HEVC slices on the test kernel

The direct mode can also stream two MPP partitions on the lab kernel
`6.12.69-rm10-slice1` at 2304×1440. Before starting an authenticated
session, opt in with an empty `live-native-slices` file inside the service
state directory. Remove it before the next session to switch back.
The marker is ignored on other kernels and resolutions. This uses the
full captured DMA frame as the encoder input. Only MPP output and
network transfer overlap.

The C callback sends a non-IDR prefix directly from MPP, followed by
the corresponding suffix on the same private socket. Both carry the
same capture timestamp. IDRs, tiny first partitions and single-packet
frames use one complete access unit. An incomplete stream is discarded
and a reconnect forces IDR. The Rust sender emits complete RTP shards
for the first FEC group and carries its remainder into the second.
A concurrent browser still needs the full frame in shared memory.

For a split test, archive the additional `live.tail` as LABEL.tail
and move it out of the state directory before the next session.
`test/au_report.py` records the first and final UDP batches separately.
The final timing requires a matching frame ID and capture timestamp.
The encode and handoff fields refer to the first delivered part.

### Timing the handoff

For a paired lab client on 6.1.172 or 6.12.69-rm10-slice1, keep the same
encoder settings, encryption, Mac interface and client between arms.
Use the same direct service throughout. In its private state directory
create `live-timing` before connecting. With no viewer connected, create
`live-python` for the legacy session or remove this marker for native.
Prepare a new, empty regular file `live.ready` owned by kvmd with mode
0600. The worker appends the capture timestamp, MPP packet timestamp,
DMA import, native flag, mirror flag and encoded length. Rust creates
`live.ingress` and `live.socket` exclusively. Start clock samples before
running the live Mac probe. Stop sampling after it disconnects. Move the
three numeric files to LABEL.ready, LABEL.ingress and LABEL.socket
between sessions. Remove both markers after the test.

Use a fresh clock file per boot with the same monotonic time units as
`test/live_report.py`. Run from the trace directory with the Mac log in
`build/LABEL-0-live.client`. For example, four 13-second runs can use
`python3 /path/to/test/au_report.py --clock clock.txt p1 d1 d2 p2`.
The default interval is seconds 3 through 11, excluding the right edge.
The board handoff and UDP metrics use one clock. The interpolated Mac
estimate ends at the VideoToolbox callback and excludes input, HDMI scanout
and presentation. Compare counts at each stage as well as percentiles.

The standalone Linux test covers lease expiry, socket permissions, exact
payloads, IDR feedback and stalled-reader recovery. Compile with
`cc -O2 -UNDEBUG test/direct-au.c -o /tmp/test-direct-au` and run the
binary in an empty temporary directory.

## Keyboard and mouse

The live service forwards authenticated GameStream keyboard and mouse messages on a dedicated local socket. Only the kvmd UID in the rm10-moonlight systemd cgroup is accepted. The helper translates fixed-size input records to the KVMD WebSocket protocol. It does not pass arbitrary commands. The video benchmark path has no input bridge. Session teardown closes the socket and releases held buttons and keys.

The keyboard path uses Mooncrater's Windows virtual key to evdev mapping and KVMD binary WebSocket event 1. The target computer selects the layout. Modifier keys stay down during chords. Duplicate key-down events are suppressed and the target handles repeats. Disconnect cleanup releases keys in reverse order. No keyboard contents are logged. Power controls and clipboard text injection are excluded. [The board-side test](test/kvmd_keyboard.py) checks the installed KVMD handler and its USB report generator with a simulated receiver. Run it after live installation, under the kvmd UID in a private device namespace.

~~~sh
ssh -T -o BatchMode=yes -o StrictHostKeyChecking=yes -o UserKnownHostsFile="$PINNED" -i "$ID" "root@$HOST" \
    'systemd-run --wait --pipe --collect --quiet --uid=kvmd --gid=kvmd -p PrivateNetwork=yes -p PrivateDevices=yes -p ProtectSystem=strict -p NoNewPrivileges=yes -p InaccessiblePaths=/run/kvmd /usr/bin/python3 -I -B -' < test/kvmd_keyboard.py
~~~

Absolute coordinates use the last valid pixel given by the client. Relative motion on an absolute USB output accumulates against the last sample, starting at screen centre when no position is known. The native HDMI frame size determines the geometry, including when the client requests another supported size. Relative input to absolute USB uses 1080p as the sensitivity reference. At 1440p it scales deltas by 4/3 and retains fractional motion. For a burst of buffered moves the helper integrates each delta and sends the latest absolute position before any button, wheel or key event. Single reports go through immediately. With the relative USB output, large deltas are split into bounded steps. No global mouse settings are changed. The bridge supports left, right, middle, side and extra buttons and accumulates both high-resolution wheel axes in units of 120.

For an optional physical motion test, start with an idle static desktop, no active viewer, the absolute USB profile and a paired probe. The two commands below move the actual pointer. Neither sends clicks, wheel events or keys. Add --qhd to match a 1440p HDMI source.

```sh
probe_mac live --seconds 6 --pointer-check --label mouse
probe_mac live --seconds 8 --pointer-timing --label pointer-timing
```

The second command samples two 48 × 48 luma windows around the source and destination of alternating 64-pixel pointer movements. It times four absolute and six relative moves, from the client API call until both regions change in a decoded frame. The callback records a hit only when 16 to 1199 pixels in each region change by more than 30 luma levels. No image is written to disk. Background animation, cursor shape and contrast may affect this proxy. It excludes display refresh and physical mouse polling. A browser comparison needs the same endpoints.

## Build on Apple Silicon

Prepare and build [Direct Hybrid](../direct-hybrid/README.md) first. Reuse its absolute environment paths for ZIG, ZSTD_SRC, USTREAMER_SRC, RM10_LIB and MPP_SRC. Use an unpatched uStreamer source tree. Add the board's AArch64 libopus.so to RM10_LIB. The test build used Zig 0.14.1, Homebrew rustc 1.100.1 with matching rust-src, Python 3.15 and system openssl. The pinned crate is downloaded and verified by SHA-256. MOONCRATER_CRATE can point to an existing .crate file.

From src/moonlight run the following.

```sh
BUILD_STD=1 ./build.sh
python3 -B test/test_bridge.py
```

For rustup with the aarch64-unknown-linux-gnu target installed, omit BUILD_STD. The legacy macOS cross-build path uses Cargo build-std with RUSTC_BOOTSTRAP scoped to the build invocation. The project keeps its artifacts under ignored build/ and target/ directories.

## Run on the board

Set HOST to the RM10 IP, PINNED to an existing verified SSH known-hosts file and ID to the key path. The live installer checks the hash of the original capture binary and saves it in /run. The preflight is intentionally specific to this tested RAM bundle. Install and rollback restart KVMD briefly.

```sh
run_board() {
    local action="$1"
    shift
    python3 -B deploy.py "$action" "$HOST" --identity "$ID" --known-hosts "$PINNED" "$@"
}
run_board live
run_board status
```

In Moonlight add the address manually. Choose HEVC, the current HDMI size, 60 FPS, SDR and enable video encryption. When the Mac shows the four digits, run `run_board pin` and enter them in the terminal. Choose **RM10 HDMI**. The eight-hour service limit is for this RAM test. To restore the original capture and stop the services use `run_board stop`. Reboot also clears the entire RAM overlay, including Direct Hybrid.

## Optional QHD input

With loop-out disconnected, run `run_board qhd` to prefer 2560×1440 at 59.95 Hz on the HDMI input. This triggers a brief HDMI hot-plug. It installs a separate runtime override for lt86102d with -Q and retains the original timing as a fallback. An independent rollback timer protects against SSH loss. Three stable 1080p60 or 1440p60 samples are required before cancelling the timer. A computer retaining a prior mode may need its display settings adjusted. Set the client to 1440p60 and check the actual decoder dimensions with `probe_mac live --qhd --seconds 11`. A lower resolution request never upscales the input. The native HDMI size in the HEVC headers determines the delivered resolution.

For 16:10 use `run_board mac` (2304×1440) or `run_board wuxga` (1920×1200). These profiles require three stable timings at the selected size and ~60 Hz. On failure the previous override is restored. Check the decoded geometry with `probe_mac live --mac 2304 --mbps 60 --seconds 9` or substitute 1920. To check the encoder lease after an actual /resume, run `probe_mac live --mac 2304 --resume-from 20 --mbps 60 --seconds 5` on an idle paired host. The client checks the rate over pinned SSH in both legs.

**Check the entire desktop too.** Correct EDID, V4L2 and HEVC dimensions do not guarantee a resized desktop. The tested source produced flat grey padding around a 1920×1080 area even with a valid 2304×1440 signal. A separate uStreamer JPEG preview showed the same issue. Resize the desktop at the HDMI source, reconnect a nested desktop session if applicable, or restore the previous mode. The bridge never crops or stretches the HDMI frame.

Use `run_board edid-default` to restore the stock HDMI policy. This setting is independent of `run_board stop`. A reboot clears both overrides.

## Reproduce the comparison

The probe uses [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c/tree/268247a0165e806bfd842b4adb2442b269213e04) at 268247a0165e806bfd842b4adb2442b269213e04 with its pinned enet and nanors submodules. Set ML_CLIENT to the checkout. Install Python websockets with its synchronous client (tested with 17.4), CMake, Xcode command line tools and OpenSSL 3. The probe uses the official pairing state machine, mTLS, RTSP, ENet, encrypted UDP and FEC. On both paths it requires hardware VideoToolbox decoding. It never renders a window.

Stop the live deployment before bench mode. The fixture generates an artificial moving panel on the board. Both paths use the same drawing function, DMA heap and VBR target. Direct uses the unmodified Hybrid 2.1.2 pipeline library including its motion classifier, and DHY2 timing v2 frames over a dedicated TLS WebSocket. It bypasses the production reverse proxy, shared-memory bridge and browser. The comparison measures sustained HEVC motion. The script fails if NV12 remains in its measurement window. This isolates the encoder and transport with a common decoder. It does not measure browser presentation, input-to-display latency, or lossless stills.

```sh
test/build-probe.sh
test/identity.sh
# Bench upload includes a QHD fixture. Requires NumPy and Pillow.
python3 -B test/panel.py
run_board bench
probe_mac() {
    python3 -B test/run.py "$HOST" --identity "$ID" --known-hosts "$PINNED" "$@"
}
probe_mac pair
probe_mac hy ml ml hy --seconds 13 --label dma
python3 -B test/report.py build/dma-*.client
run_board stop
run_board live
probe_mac live --seconds 10 --label camera
probe_mac live --seconds 7 --label reconnect
python3 -B test/report.py build/dma-*.client --live build/camera-0-live.client build/reconnect-0-live.client
```

The 30-minute benchmark fixture uses a private random bearer token and a certificate trusted by the probe. Request a new test identity after the two-day certificate expires. The live probe stores only numeric timing, frame and size metadata. For synthetic frames only, a short suffix and byte count let the analyzer match access units across RTP padding and WebSocket delivery. It excludes three seconds of startup and 200 ms at the end, rejects ambiguous matches and estimates clock offset from the five lowest round trips out of 36 before and after each run. A midpoint estimate assumes symmetric routes. Clock bias and network jitter affect absolute latency. The endpoints are the start of frame processing and completion of hardware decode. Results do not include drawing the synthetic input, HDMI scan-out or display refresh.

## QHD rate and quality test

Use the bench setup above, including pairing. The default font for `test/panel.py` is Arial on macOS. Pass `--font PATH` on another system and keep the generated panel identical on host and board. The following example uses the synthetic server exclusively. FFmpeg with HEVC decoding and NumPy are required for scoring.

```sh
i=0
for rate in 20 40 60 40 60 20 60 20 40; do
    i=$((i+1))
    probe_mac ml --qhd --mbps "$rate" --seconds 12 --label "vbr$i-$rate" --synthetic-quality
done
python3 -B test/rates.py build/vbr[1-9]-*-0-ml.client
run_board stop
run_board live
```

Use a fresh label prefix on subsequent runs. Check receiver logs for failures and incomplete runs before scoring. The scorer rejects ambiguous mappings. Rerun failed trials with new names and pass only the accepted files. The default samples 48 common indices. To score every shared frame, pass their count as `--count N`. The captured HEVC and exported reference and example panels are synthetic only. Live trials keep numeric data only.

The December 14 RM10 test included three completed trials per rate. Trial 6 (20) had ambiguous matches and trial 7 (60) had decryption errors. Trials 11 and 10 respectively replaced them. We matched 4,117 timing samples and scored 282 common frame numbers per trial. PSNR uses pooled squared luma error on a 744×780 scrolling text region, with peak 255. SSIM uses non-overlapping 8×8 blocks. Timing covers feeding MPP through completion of VideoToolbox decode.

| Target Mbit/s | HEVC payload Mbit/s | FPS | Median ms | p95 ms | Text PSNR-Y dB | Text SSIM |
|---:|---:|---:|---:|---:|---:|---:|
| 20 | 19.11 | 57.19 | 27.81 | 70.32 | 34.91 | 0.98214 |
| 40 | 28.76 | 56.17 | 32.77 | 78.08 | 49.19 | 0.99944 |
| 60 | 29.31 | 56.07 | 32.61 | 78.23 | 53.61 | 0.99980 |

The tested VBR scene did not sustain 40 or 60 Mbit/s. Payload excludes audio, packet overhead and FEC. Separate live QHD tests verified both higher targets in MPP and native decoded frame sizes.

## 2304×1440 transport and packetization tests

Use the bench setup above. The 1440p fixtures share one scrolling panel. The text printed in that panel stays identical at both widths. Run each mode separately, with a new prefix for each series. The scorer expects labels of the form `path1-20` and logs with matching `.client`, `.clock`, `.board`, `.server`, `.hevc` and, for Moonlight, `.ingress` files.

```sh
i=0
for spec in hy20 ml20 ws20 ml60 ws60 ml60 ws60 ws20 ml20 hy20; do
    i=$((i+1))
    rate=${spec#??}
    probe_mac "${spec%??}" --mac 2304 --mbps "$rate" --seconds 10 --label "path$i-$rate" --synthetic-quality
done
run_board stop
run_board live
python3 -B test/test_paths.py
python3 -B test/compare_paths.py build/path*-0-*.client
```

The `ws` control runs the same MPP encoder without Hybrid classification over the same TLS WebSocket as `hy`. These synthetic WebSocket paths use Python send and receive loops. Ordered messages are checked by index, length and suffix, including long stalls. Moonlight uses the depacketized HEVC size, suffix and timing, with a separate ingress check against its frame number. Timing stops at hardware decode. The scorer replays the recordings separately through FFmpeg, scoring all common animation indices. In `build/paths.json`, timing pairs are median and p95 in milliseconds. The two trace arrays give encode and decode completion times in ms relative to the steady window. Whole-board CPU usage and eth0 throughput include background activity. The HEVC payload excludes transport overhead.

## ARMv8 encrypted video

A normal build produces both `build/rm10-moonlight` (portable) and `build/rm10-moonlight-arm-crypto` (the pinned RustCrypto AES and POLYVAL crates with ARMv8 acceleration enabled). The default for both `run_board live` and `run_board bench` is armv8. Both variants request encrypted video with the same FEC settings. To roll back for this RAM session, run `run_board live --crypto portable` and reconnect. A live deployment restarts the Moonlight service. Rebuild first when switching from an older release.

For a direct comparison, use the existing paired synthetic fixture and an idle viewer. The following commands interrupt playback. Use the helpers defined above. Start with a fresh set of labels. The probe keeps timings and short synthetic frame identifiers. It does not save video. Verify zero decode errors, negotiated 2304×1440 and successful trials in the client output. The analysis script reports milliseconds as [median, p95]. The sender-to-receiver interval includes sender scheduling, network transit and frame reassembly before the decoder. It is subject to cross-host clock error. It checks frame IDs and lengths against the packetizer and additionally compares totals at the animation indices shared by all runs.

```sh
run_board stop
i=0
previous=none
for variant in portable armv8 armv8 portable armv8 portable portable armv8; do
    i=$((i+1))
    if [ "$variant" != "$previous" ]; then
        run_board bench --crypto "$variant" || break
        previous="$variant"
    fi
    probe_mac ml --mac 2304 --mbps 60 --seconds 12 --label "arm${i}${variant}-60" || break
done
run_board live --crypto armv8
python3 -B test/crypto_report.py build/arm[1-8]*-60-0-ml.client
```

### Offline packet benchmark

For a separate offline test, build with `PROFILE_PACKETS=1 BUILD_STD=1 ./build.sh`. Copy only the two packet benchmarks and a text file of synthetic frame sizes to a test directory on ARM64. Supply 1–1024 whitespace-separated sizes between 32 and 256000 bytes. In this test we took every seventh matched encoded size from the two ml60 ingress logs, in order.

```sh
for variant in baseline accelerated accelerated baseline; do
    ./packet-"$variant" --paced < sizes.txt
done
```

Each invocation warms up with one pass. The timed pass prints index, bytes, encryption flag, FEC percentage, elapsed nanoseconds and a check value. Compare checks across builds for the same index and settings. Paced mode exercises only encrypted video with 10% FEC, waiting at least 16.667 ms between starts. Omitting `--paced` measures burst throughput and rotates four combinations of FEC and encryption using fixed synthetic data in memory. Neither benchmark opens the network or accesses HDMI. These measurements exclude the sender, decoder and network.

## Interrupt affinity on RM10

This is an opt-in experiment for the tested four-core Linux 6.1.172 board. It changes only IRQ 84 (RKCIF to CPU1), IRQ 108 (RKVENC to CPU2) and IRQ 75 (active Ethernet to CPU3). USB and the second, idle Ethernet IRQ stay on CPU0. The helper checks the GIC numbers, names, online CPUs and original masks. It uses a transient five-minute systemd timer to restore the masks even after SSH loss. The timer covers IRQs only. No boot configuration is modified.

Use `run_board` and `probe_mac` above, an already paired probe, a working live ARMv8 deployment with `--video python` for the memsink observer and fresh test labels. First run these commands during an active 2304×1440 Moonlight session. The observer reads the 176-byte uStreamer v11 metadata header only. Its V4L2 timestamps have millisecond resolution. An occasional missed sample does not imply a dropped video frame.

```sh
irq_board() {
    ssh -T -o BatchMode=yes -o ClearAllForwardings=yes -o ForwardAgent=no \
        -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes \
        -o UserKnownHostsFile="$PINNED" -i "$ID" "root@$HOST" \
        "python3 -I -B - $1" < test/irq_affinity.py
}
irq_board check
irq_board live > build/irq-live.jsonl
```

After disconnecting the client, run the second phase. This restarts the video services. Both layouts use the same ARMv8 binary and encrypted motion fixture. The fixture bypasses capture, so only the live phase tests RKCIF. The benchmark requires the Mac and board clocks to keep advancing normally. Check each receiver log for decoding and connection errors.

```sh
(
    set -eu
    restore_test() {
        irq_board restore > build/irq-restored.json || echo "Check the IRQ rollback timer"
        run_board live --crypto armv8
    }
    trap restore_test EXIT
    run_board stop
    run_board bench --crypto armv8
    irq_board arm > build/irq-armed.json
    i=0
    for layout in stock split split stock split stock stock split; do
        i=$((i+1))
        irq_board "$layout" > "build/irq$i-$layout-start.json"
        probe_mac ml --mac 2304 --mbps 60 --seconds 12 --label "irq${i}${layout}-60"
        irq_board status > "build/irq$i-$layout-end.json"
    done
)
python3 -B test/irq_report.py build build/irq[1-8]*-60-0-ml.client
```

After the live service restarts, reconnect the viewer. The report in `build/irq.json` checks the actual per-CPU interrupt deltas and the final restoration. Each timing pair is a median and p95 in milliseconds. The live measurement starts at the V4L2 timestamp and ends at encoded frame readiness. The synthetic measurement starts when a generated frame enters MPP and ends at Mac hardware decode. They overlap at the encoder and cannot be added together.

## Experimental VEPU511 HEVC slices

[Linux 6.12 test image and rollback](../../research/rm10-612/README.md).
**Experimental and disabled by default.** Early lab runs suffered resets.
A live HDMI run on the original 6.12 build showed a large burst of encoder
interrupts before another reset. Check the image hash as the opt-in VEPU511
IRQ build has the same kernel release. Use a one-shot test boot only.

The 2304×1440 8-bit HEVC mode uses 72 columns of 32-pixel CTUs, split into
23 and 22 rows. The default encoder API still returns a complete AU. The
optional split path holds the DMA buffer until end of image and drains MPP
while encode_put_frame waits for the input task to return. MPP's low-delay
mode disables re-encoding. The first prefix may be sent while MPP is still
producing the final packet.

Only an explicitly selected lab session on 6.12.69-rm10-slice1 can request
partial output. The synthetic fixture reads the private state file slice-mode
at stream start. Its values are whole (default), join (split then wait for EOI)
and early (split and dispatch). The HDMI reader selected by `--video python` has a separate opt-in sentinel
live-slices in its private state directory. That path uses a bounded local
datagram for the prefix, keeps the shared full frame intact, validates the
timestamp, serial and byte prefix and requests a keyframe on mismatch.
Do not enable it on a production deployment.

The source pipe marks prefixes with bit 7 and suffixes with bit 6. There is a
bounded continuation channel per AU. IDRs, small AUs and prefixes outside the
first-block size budget are sent in full. Only complete RTP payloads enter
the first FEC group. The rest of the prefix is prepended to the suffix with
no intermediate padding. Both encrypted groups share an RTP timestamp and frame
number with consecutive sequence and nonce counters. The first header uses a
full last-payload hint. This relies on Moonlight's HEVC Annex B parser, which
ignores this hint. This path is not for AV1. A failed continuation, including
an oversized second group, causes a fresh IDR request.

The synthetic experiment adds ml.parts and ml.socket to the private working
directory. Save their numeric contents over the pinned SSH connection after
each run, next to the corresponding .client, .server, .board, .ingress and
.clock logs, using the same stem and the extensions .parts and .socket.
A completed first socket batch is a local send completion. It does not
measure when a packet reaches the wire or the client. The last handoff ends
when the final batch is queued. Neither metric includes display presentation.

```sh
python3 -B test/slice_report.py whole=build/sl1whole-60-0-ml.client \
    join=build/sl2join-60-0-ml.client early=build/sl3early-60-0-ml.client
```

The per-run `source_slowest_ms` includes source frames that never got a
decoder match. Compare `source_slowest_first_ms` with that full call duration,
check `source_slowest_matched`, and inspect `decoded_max_gap_ms` for pauses
on the Mac. A single long stall can be invisible in both p50 and p95.

### Local receiver on RM10

The synthetic test has three pipe modes on the 6.12 trial kernel. Use an
idle encoder and the same build assets as for the Mac test. No Moonlight
service or live HDMI source is involved in these modes.

```sh
for mode in whole early join join early whole; do
    test/encoder-only.sh "$HOST" "$ID" "$PINNED" "pipe-$mode" 480 || break
done
```

Each invocation starts a producer and a receiver in a temporary directory,
under the unprivileged service account and with a private network namespace.
The producer uses the MPP callback and the same 13-byte frame header as the
Moonlight server. The receiver timestamps complete reads, validates flags,
sizes and source timestamps, then reconstructs each access unit. Both peers
hash the ordered sequence of length-prefixed units. The producer hashes its
original, unsplit byte sequence after writing each unit. A mismatch invalidates
the entire run. No encoded frames are retained.

Use 300–3600 frames. The test verifies all frames and omits the first 3 s and
last 200 ms from timing statistics. Pairs in ms are median and p95. The
first_received_ms value records when the complete first message is available.
The complete_ms value ends when the last message is available. The time
difference between those events is lead_ms. The before_eoi count compares
first arrival to the observed end of MPP output in the same monotonic clock.
Join enables hardware slices and sends one complete message. Early transmits
an eligible first slice immediately. Timing does not include video decoding.
The callback can block on the pipe, so compare the full MPP times too.

## Upstream notices

Mooncrater 0.1.0 includes code adapted from moonshine by Hans Gaiser. See its LICENSE-MIT, LICENSE-APACHE, src/transport/moonlight/LICENSE, PROVENANCE.md and THIRD_PARTY_LICENSES.md inside the pinned crate. Keep those notices with any redistribution. The test client links moonlight-common-c and its dependencies under their upstream terms. The capture build uses this repository's existing patched uStreamer and Zstandard. No third-party source trees or built executables are committed.

### HDMI timing traces

Build capture.py with RM10_LAB_TIMING=1 for the bounded numeric encoder
trace. Pre-create /dev/shm/rm10-ve.trace as a private regular file owned by
the capture user on the test boot. RM10_LAB_REFRESH=1 additionally enables
forced intra coding of the top 704 rows at QP 18 for the 2304×1440 test.
Use the same refresh setting in both arms. It increases traffic on an
otherwise idle HDMI input. It does not reproduce a moving desktop.
Rebuild without these flags before normal use.

Create live-timing in the server state directory for the socket trace.
Use live-slices for the early arm. With timing compiled in, live-join
plus live-timing explicitly requests hardware slices and whole-frame
delivery. Remove both live-slices and live-join for an unsplit control.
Change markers only while idle. Check hw_split and partial in each log.
A leftover socket alone could activate hardware splitting in the earlier
lab build. This happened in the control after the ten-minute run, so that
comparison measures early delivery versus joining, both with hardware
splitting. The explicit join selector was added after that test.
After stopping each test, retain
the timing file live.socket as LABEL.socket, the encoder trace as LABEL.ve,
and the live client trace as build/LABEL-0-live.client. Do not mix boots.
The client trace must have a dash instead of a synthetic scene ID.

Run python3 -B test/live_report.py LABEL --root DIR on those files with:

* clock.txt, one JSON array per batch of monotonic probes in increasing
  time order. Use the median client midpoint, median board-minus-client
  offset and minimum RTT in microseconds, using the five fastest of
  24 round trips, at intervals of roughly 14 seconds.
* watch.log, sampled every two seconds. Each tick line contains the word
  tick, monotonic board microseconds, millidegrees C, trace and socket byte
  counts, cumulative eth0 TX bytes, and cumulative CIF and encoder IRQs.

The steady window excludes the first three seconds and last 200 ms.
Use --window-seconds 40 to compare the same interval in unequal runs.
Timing triples are median, p95 and maximum. The first socket timestamp
refers to sending the first group, measured from the capture process's
encode marker. Count a lead only if sent before the final encoder packet.
Mac completion includes VideoToolbox decoding. Interpolated clocks can
still be biased by asymmetric network delay. Neither HDMI acquisition nor
presentation is included. Interface traffic includes telemetry.

### Packet timing on a Mac

For a separate diagnostic client use a private scratch directory, a build
subdirectory and the existing paired measurement identity in build/private.
Keep ML_CLIENT at 268247a0165e806bfd842b4adb2442b269213e04 and set TEST
to the absolute path of this test directory. The opt-in build uses a temporary
client copy. It refuses to replace an existing build/probe.dylib.

```sh
umask 077
sh "$TEST/build-net-probe.sh"
RM10_VIDEO_TIMES="$PWD/trial.dat" python3 -B "$TEST/run.py" "$HOST" live \
    --identity "$KEY" --known-hosts "$PINNED" --label trial --seconds 30 \
    --mac 2304 --mbps 60
python3 -B "$TEST/net_report.py" . trial
```

Use a fresh label and a new timing file per connection. This instrumented
client requires macOS, an idle paired host and encrypted video. It records
frame numbers and monotonic receive timestamps for decrypted video packets.
No packet contents are written. The kernel timestamp is converted from Mach
ticks to the probe clock on each read. Packet records are buffered until the
video thread exits. Missing timestamps, truncated messages or more than 131072
packet entries invalidate the sample. Test only one connection per invocation.
No wireless interface settings are changed by this client.

The matched interval uses frames submitted from 8 to 22 seconds after the
first frame. The longer window excludes 1.5 seconds of initialisation and the
last half second. Each pause above 40 ms is counted between hardware decoder
callbacks. The report counts coincident gaps in the first received packets
of those frames. These intervals measure pacing, not one-way network delay
or display latency. Sequence gaps can combine several source intervals.

## Color diagnostics on a Mac

Rebuild the measurement library with the current test/probe.c. By default
the first decoded frame reports only format metadata. The optional SDR
chart test requires the paired measurement client and exclusive use of
Moonlight. Generate the offline target with
`python3 -B test/color_chart.py > RM10-SDR.html`. Display the 24 patches
fullscreen on the 2304×1440 SDR source. Close all viewers. From the
measurement directory with build/private and build/probe.dylib run

```sh
python3 -B "$TEST/run.py" "$HOST" live --mac 2304 --mbps 60 --seconds 5 \
  --color-chart --label chart --identity "$ID" --known-hosts "$PINNED"
```

With this explicit option the Mac samples 32×32 centers on three decoded
NV12 pictures. Only the summary and timing data are logged. It checks a
grey sequence, sample stability and the residual against four ideal
RGB-to-YCbCr transforms. A poor fit or ambiguous runner-up yields no
recommendation. This measures the combined path from chart to decoder,
including any upstream VDI or display processing. It cannot prove display
gamut, transfer curve or the accuracy of a physical panel. Avoid forcing
a wider gamut or a different range based on input metadata alone.
