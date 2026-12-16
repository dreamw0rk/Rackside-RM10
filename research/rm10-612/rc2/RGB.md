# RM10 RC2.6 candidate and Prizma 0.13

[Live results](RGB-RESULTS.md) show intermittent RGB startup and frame drops. The installed RC2.5 remains the reference. The current tree builds a laboratory image with separate HD and Wide units.

This optional path uses the stock RC2.4 boot image and the same paired Moonlight service. Select **4:4:4 · 1080p RGB** or **4:4:4 · 1440p RGB** in [Prizma](../../../src/rackside-native/README.md) and confirm the display change. The session panel opens with ⌘I. Returning to **Adaptive 4:2:2** ends the session, waits for DVBM and reconnects. Each hardware transition can interrupt HDMI and force a VDI reconnect. Auto and base 4:2:0 affect local presentation. There is no new listening port.

## Boundaries

- Keep the ordinary profile on 2304 × 1440 progressive 60 Hz, DVBM with Adaptive 4:2:2. The active projection and persisted profile must match. Use the supported board and bridge firmware, a free capture device, a disconnected loop-out and a source that negotiates the tested SDR AVI profile at 1080p60 (12280410) or 2304 × 1440 at 60 Hz (12080800). The service rejects other profiles.
- The client checks pairing and uses the system SSH client with a trusted host key and noninteractive public-key access. The board unit is deliberately absent from boot targets. It handles one fresh authenticated Moonlight lease. A 25-second wait without a client, termination of the lease, failed capture or the watchdog ends the temporary session.
- The HD unit temporarily switches LT86102D to 1080p. The Wide unit keeps the original EDID and skips the initial hard reset. Both reset the bridge during recovery. LT6911C changes are volatile. The companion module must match the kernel notes and module SHA-256 exactly. No EDID is saved to the user profile. The driver can leave an out-of-tree taint until the next reboot.
- A normal UYVY capture warms up the transmitter. The service checks geometry, AVI metadata, bridge clock, register profile and RGB3 support. Some relocks restore UYVY despite an initially correct readback. The HD path pulses B044. Wide submits one transaction, preserving clock control and calibration. Each activation attempts RGB once. A later attempt starts after a verified return to DVBM. Partial states are refused. A failed switch can take longer than a successful one.
- RKCIF exports six packed RGB888 DMA-BUFs with pitch 5760 or 6912 bytes. VEPU511 imports the full main frame after capture. There is no ISP mid-frame encoding in this path. NEON still prepares the enhancement signal. The two HEVC encoders divide the requested rate 2:1 subject to the saved cap. Both bitstreams are lossy 4:2:0. Unchanged 64 × 32 tiles can recover finer chroma via the v3 residual layer. A changed tile uses base chroma until a matching detail update arrives. This does not provide lossless 4:4:4 or a guaranteed wire rate.
- The sender checks buffer shape, cadence, sequence and lease. The service checks for additional CSI errors after startup and for temperature. A startup CRC has been observed. Quality on arbitrary content, physical pixel phase and optical latency require separate instrumentation. A numeric client run measures completion of rendering into a private texture. The small solid color indicator is never the displayed desktop.

## Recovery and validation

The main process holds both the video configuration lock and the capture lock. ExecStopPost runs in a fresh process. It stops the temporary session, validates ownership, removes only matching temporary overrides, unloads the companion, resets the bridge, rechecks timing, compares the profile and starts the paired server. The ISP proof runs after releasing the capture lock. The fallback remains available on loss of timing. Systemd status and logs for rm10-rgb.service and rm10-rgb-wide.service distinguish a failed switch from a failed restore. A complete board freeze may require physical power cycling.

The installed controller reports ready=rgb444 on an active RGB session, requested=dvbm for the stored mode and ready=dvbm after successful restoration. When testing the same service in RAM over RC2.4, the older controller reports the ready marker as dvbm even while RGB is active. Use module readback, the sender's rgb444 log and applied v3 frames to validate that case.

## Build

Use the existing [ARM64 build instructions](../dual444/README.md) for sender and grab and the pinned [companion module](../rgb888/README.md). Keep sender, sender-wide, grab and grab-wide in the same directory. Set the paths below to a fresh staging directory, the verified RC2.4 image and compatible squashfs-tools. This creates an unsigned experimental image for the custom A/B setup. It has no signing keys, pairing data or client identity.

```sh
python3 -IB test_rgb_service.py
python3 -IB rgb-image.py "$BIN/sender" "$MODULE" "$STAGE" \
    --source "$RC24" --output "$CANDIDATE"
```

The packager checks the input digest, keeps every unrelated entry byte-identical, verifies all entries after a new extraction and prints the boot digest. Run the slot simulation in [check-slots.py](../check-slots.py) with the matching A and B images in an isolated Linux environment. Check unit dependencies and dynamic loaders in the candidate root. The grab helper links statically. Verify the payload in RAM before updating an inactive slot. Keep the known-good image and recovery intact.
