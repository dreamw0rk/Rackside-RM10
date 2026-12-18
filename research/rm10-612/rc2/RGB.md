# RM10 RC2.6 candidate and Prizma 0.14

[Live results](RGB-RESULTS.md) show intermittent RGB startup and frame drops. The installed RC2.5 remains the reference. The current tree builds a laboratory image with separate HD and Wide units.

This optional path uses the stock RC2.4 boot image and the same paired Moonlight service. Select **4:4:4 · 1080p RGB** or **4:4:4 · 1440p RGB** in [Prizma](../../../src/rackside-native/README.md) and confirm the display change. The session panel opens with ⌘I. Returning to **Adaptive 4:2:2** ends the session, waits for DVBM and reconnects. Each hardware transition can interrupt HDMI and force a VDI reconnect. Auto and base 4:2:0 affect local presentation. There is no new listening port.

## Boundaries

- Keep the ordinary profile on 2304 × 1440 progressive 60 Hz, DVBM with Adaptive 4:2:2. The active projection and persisted profile must match. Use the supported board and bridge firmware, a free capture device, a disconnected loop-out and a source that negotiates the tested SDR AVI profile at 1080p60 (12280410) or 2304 × 1440 at 60 Hz (12080800). The service rejects other profiles.
- The client checks pairing and uses the system SSH client with a trusted host key and noninteractive public-key access. The board unit is deliberately absent from boot targets. It handles one fresh authenticated Moonlight lease. A 25-second wait without a client, termination of the lease, failed capture or the watchdog ends the temporary session.
- The HD unit temporarily switches LT86102D to 1080p. The Wide unit keeps the original EDID and skips the initial hard reset. Both reset the bridge during recovery. LT6911C changes are volatile. The companion module must match the kernel notes and module SHA-256 exactly. No EDID is saved to the user profile. The driver can leave an out-of-tree taint until the next reboot.
- A normal UYVY capture warms up the transmitter. The service checks geometry, AVI metadata, bridge clock, register profile and RGB3 support. Some relocks restore UYVY despite an initially correct readback. The HD path pulses B044. Wide submits one transaction, preserving clock control and calibration. The Wide unit permits one guarded requalification before module activation if the bridge fully returns to UYVY. Partial states are refused. A failed switch can take longer than a successful one.
- RKCIF exports six packed RGB888 DMA-BUFs with pitch 5760 or 6912 bytes. VEPU511 imports the full main frame after capture. There is no ISP mid-frame encoding in this path. NEON still prepares the enhancement signal. The two HEVC encoders divide the requested rate 2:1 subject to the saved cap. Both bitstreams are lossy 4:2:0. Unchanged 64 × 32 tiles can recover finer chroma via the v3 residual layer. A changed tile uses base chroma until a matching detail update arrives. This does not provide lossless 4:4:4 or a guaranteed wire rate.
- The sender checks buffer shape, cadence, sequence and lease. The service checks for additional CSI errors after startup and for temperature. A startup CRC has been observed. Quality on arbitrary content, physical pixel phase and optical latency require separate instrumentation. A numeric client run measures completion of rendering into a private texture. The small solid color indicator is never the displayed desktop.

## LT6911C Wide startup

At 2304 × 1440 the stock 49.25.3.3.1 bridge program can set B041 back to 23 hex while the remaining five registers still match the RGB profile. It programs the divider before the packet format and color matrix. The dedicated LT6911C IRQ count distinguishes loss and reacquisition from an uninterrupted signal even when cached V4L2 timings stay the same. Repeated register reads can be disruptive on their own.

1. Keep the original EDID. Preflight the input, UYVY, calibration and AVI metadata and check that the IRQ count remains constant. The Wide preflight reads at most four fields per I²C transaction, leaving the gate closed between groups for 60 ms. It waits an additional 320 ms after the snapshot for delayed IRQs, then requires an unchanged IRQ count through the hardware and clock checks. It performs at most five observations with different quiet intervals and checks the overall 43-second budget before each commit. A transient 900F value of 7F or unsettled mode bytes (observed 01 FF, 00 01, 01 00) defer qualification while the physical profile remains UYVY. A fresh exact 01 01 is mandatory before writing. Never force the bit.
2. Verify the prefix, calibration, PLL and clock first. Set all six registers and read them back in the selected banks in one 24-message transaction. Close the host gate, wait passively, then check B041, D211 and AVI. Validate source continuity at module activation, client connection and during the stream.
3. If sync changes during settling, require at least one new IRQ, a stable timing interval, the exact same qualified UYVY profile and clock, exclusive ownership and unchanged projection. The kernel can publish new timings via the 1500 ms FW_CHECK_MS poll without a second edge. Only then allow one additional commit under the same launch. Keep the recovery marker until teardown. Any failed read, unexpected divider, partial profile, second loss or new viewer aborts the transition. Once streaming, a new interruption ends the session. The 1080p path is unchanged.
4. Count `committed` events, `source-changed`, `mode-not-ready` and `clock-not-ready` checks, and `rearmed` events separately. A launch with two commits is a recovered launch. It must not count toward the single-write success rate. Check for `DVBM restored`, the original persisted profile and the active server after every run.

Run `python3 -IB test_rgb_service.py` here and `python3 -B -m unittest -q test_rgb` in ../rgb888 for hardware-free regression tests. Hardware trials use the matching module and RAM-only units. The startup IRQ guard requires a separate interrupt named lt6911c in /proc/interrupts.

### Revised Wide timing and qualification

The Wide path takes the first check immediately, credits IRQ-stable elapsed time during setup and checks the final sample at the quiet deadline. An IRQ invalidates qualification. A passive re-lock may use up to 16 seconds within the shared deadline. Post-write verification still uses 1.5 and 1.1 seconds and retains the profile and clock checks.

On RC2.5 B with the candidate Wide payload in RAM at 2304 × 1440, 59.94 Hz, the first timing variant passed seven of eight sessions. The remaining session timed out before a write. With the revised re-lock window all eight sessions completed with one commit each. Two needed extra read-only qualification. Median start fell from 14.14 seconds in twelve LT16 starts to 11.43 seconds. The maximum in the new series was 28.08 seconds. All returned to DVBM. These were short trials with the existing Prizma 0.13 measurement client. They do not establish long-session reliability or confirm the full candidate boot.

## Recovery and validation

The main process holds both the video configuration lock and the capture lock. ExecStopPost runs in a fresh process. It stops the temporary session, validates ownership, removes only matching temporary overrides, unloads the companion, resets the bridge, rechecks timing, compares the profile and starts the paired server. The ISP proof runs after releasing the capture lock. The fallback remains available on loss of timing. Systemd status and logs for rm10-rgb.service and rm10-rgb-wide.service distinguish a failed switch from a failed restore. A complete board freeze may require physical power cycling.

The installed controller reports ready=rgb444 on an active RGB session, requested=dvbm for the stored mode and ready=dvbm after successful restoration. When testing the same service in RAM over RC2.4, the older controller reports the ready marker as dvbm even while RGB is active. Use module readback, the sender's rgb444 log and applied v3 frames to validate that case.

## Build

Use the existing [ARM64 build instructions](../dual444/README.md) for sender and grab and the pinned [companion module](../rgb888/README.md). Keep sender, sender-wide, grab and grab-wide in the same directory. Set the paths below to a fresh staging directory, the verified RC2.4 image and compatible squashfs-tools. This creates an unsigned experimental image for the custom A/B setup. It has no signing keys, pairing data or client identity.

```sh
python3 -IB test_rgb_service.py
python3 -IB rgb-image.py "$BIN/sender" "$MODULE" "$STAGE" \
    --source "$RC24" --output "$CANDIDATE" --moonlight "$MOONLIGHT_ARM64"
```

Set `MOONLIGHT_ARM64` to the newly built [ARM64 server](../../../src/moonlight/README.md). Omitting `--moonlight` retains the original server and disables HDMI sound. The packager checks the input digest, keeps every unrelated entry byte-identical, verifies all entries after a new extraction and prints the boot digest. Run the slot simulation in [check-slots.py](../check-slots.py) with the matching A and B images in an isolated Linux environment. Check unit dependencies and dynamic loaders in the candidate root. The grab helper links statically. Verify the payload in RAM before updating an inactive slot. Keep the known-good image and recovery intact.
